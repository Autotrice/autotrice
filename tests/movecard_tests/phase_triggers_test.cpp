/** @file phase_triggers_test.cpp
 *  @brief Phase triggers offered when the turn reaches a phase (trigger-types slice 3, TRIG-S3b).
 *         Has its own scripts and deck; scripts are made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_card_effects.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_trigger_offers.h"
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
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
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
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_mode.h>
#include <libcockatrice/rules/trigger_spec.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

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

std::string swarmScript()
{
    std::string text = "Name:Test Swarm Bell\nManaCost:B\nTypes:Artifact\n";
    for (int i = 0; i < 30; ++i) {
        text += "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigLife\n";
    }
    return text + "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n";
}

const std::string kSwarm = swarmScript();

const char *kScripts[][2] = {
    {"bell", "Name:Test Bell\nManaCost:2\nTypes:Artifact\n"
             "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigDraw | "
             "TriggerDescription$ At the beginning of your upkeep, draw a card.\n"
             "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n"},
    {"clock", "Name:Test Clock\nManaCost:2\nTypes:Artifact\n"
              "T:Mode$ Phase | Phase$ Draw | ValidPlayer$ Player | TriggerZones$ Battlefield | Execute$ TrigLife\n"
              "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    // Teferi's Puzzle Box, as written.
    {"box", "Name:Test Puzzle Box\nManaCost:4\nTypes:Artifact\n"
            "T:Mode$ Phase | Phase$ Draw | ValidPlayer$ Player | TriggerZones$ Battlefield | Execute$ TrigChangeAll\n"
            "SVar:TrigChangeAll:DB$ ChangeZoneAll | DefinedPlayer$ TriggeredPlayer | Defined$ TriggeredPlayer | "
            "Origin$ Hand | Destination$ Library | LibraryPosition$ -1 | RememberChanged$ True | "
            "ForgetOtherRemembered$ True | SubAbility$ DBDraw\n"
            "SVar:DBDraw:DB$ Draw | NumCards$ X | Defined$ TriggeredPlayer | SubAbility$ DBCleanup\n"
            "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\nSVar:X:Remembered$Amount\n"},
    {"watchman", "Name:Test Watchman\nManaCost:2\nTypes:Artifact\n"
                 "T:Mode$ Phase | Phase$ End of Turn | ValidPlayer$ Opponent | TriggerZones$ Battlefield | "
                 "Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"herald", "Name:Test Herald\nManaCost:2\nTypes:Artifact\n"
               "T:Mode$ Phase | Phase$ BeginCombat | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigLife\n"
               "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"odd", "Name:Test Odd\nManaCost:2\nTypes:Artifact\n"
            "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | Execute$ TrigOdd\nSVar:TrigOdd:DB$ Bogus\n"},
    {"sweeper", "Name:Test Sweeper\nManaCost:2\nTypes:Artifact\n"
                "T:Mode$ Phase | Phase$ Cleanup | ValidPlayer$ You | Execute$ TrigLife\n"
                "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"gated", "Name:Test Gated\nManaCost:2\nTypes:Artifact\n"
              "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | IsPresent$ Creature.YouCtrl | "
              "TriggerZones$ Battlefield | Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"landgate", "Name:Test Landgate\nManaCost:2\nTypes:Artifact\n"
                 "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | CheckSVar$ X | "
                 "SVarCompare$ GE2 | Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"
                 "SVar:X:Count$Valid Land.YouCtrl\n"},
    {"history", "Name:Test History\nManaCost:2\nTypes:Artifact\n"
                "T:Mode$ Phase | Phase$ End of Turn | ValidPlayer$ You | TriggerZones$ Battlefield | CheckSVar$ X | "
                "Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"
                "SVar:X:Count$LifeYouGainedThisTurn\n"},
    {"bear", "Name:Test Bear\nManaCost:1\nTypes:Creature Bear\nPT:2/2\n"},
    {"morbid", "Name:Test Morbid\nManaCost:2\nTypes:Artifact\n"
               "T:Mode$ Phase | Phase$ End of Turn | ValidPlayer$ You | TriggerZones$ Battlefield | CheckSVar$ X | "
               "SVarCompare$ GE1 | Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"
               "SVar:X:Count$Morbid.1.0\n"},
    {"tax", "Name:Test Tax\nManaCost:W\nTypes:Enchantment\n"
            "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigLife | "
            "CheckSVar$ Y | SVarCompare$ GTX\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"
            "SVar:X:Count$Valid Land.YouCtrl\nSVar:Y:PlayerCountOpponents$HighestValid Land.YouCtrl\n"},
    {"quest", "Name:Test Quest\nManaCost:B\nTypes:Enchantment\n"
              "T:Mode$ Phase | Phase$ End of Turn | TriggerZones$ Battlefield | Execute$ TrigLife | CheckSVar$ X | "
              "SVarCompare$ GE2\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"
              "SVar:X:PlayerCountRegisteredOpponents$HighestLifeLostThisTurn\n"},
    {"anylifelost", "Name:Test AnyLifeLost\nManaCost:1 W U B\nTypes:Creature\nPT:2/4\n"
                    "T:Mode$ Phase | Phase$ End of Turn | TriggerZones$ Battlefield | Execute$ TrigLife | "
                    "CheckSVar$ X | SVarCompare$ GE4\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"
                    "SVar:X:PlayerCountDefinedRegistered$HighestLifeLostThisTurn\n"},
    {"leftgrave",
     "Name:Test Leftgrave\nManaCost:2\nTypes:Artifact\n"
     "T:Mode$ Phase | Phase$ End of Turn | ValidPlayer$ Player | TriggerZones$ Battlefield | CheckSVar$ X | "
     "Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"
     "SVar:X:Count$LeftGraveyardThisTurn Card.YouOwn\n"},
    {"anvil", "Name:Test Anvil\nManaCost:2\nTypes:Artifact\n"
              "T:Mode$ Phase | Phase$ Draw | ValidPlayer$ Player | TriggerZones$ Battlefield | Execute$ TrigDraw\n"
              "SVar:TrigDraw:DB$ Draw | Defined$ TriggeredPlayer | NumCards$ 1\n"},
    {"dance", "Name:Test Dance\nManaCost:1 B\nTypes:Enchantment Aura\nK:Enchant creature\n"
              "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ Player.EnchantedController | TriggerZones$ Battlefield | "
              "OptionalDecider$ EnchantedController | Execute$ TrigDraw\n"
              "SVar:TrigDraw:DB$ Draw | Defined$ TriggeredPlayer | NumCards$ 1\n"},
    {"granter", "Name:Test Granter\nManaCost:2\nTypes:Enchantment\n"
                "S:Mode$ Continuous | Affected$ Artifact.YouCtrl | AddTrigger$ TrigCombat | Description$ grants\n"
                "SVar:TrigCombat:Mode$ Phase | Phase$ BeginCombat | ValidPlayer$ You | TriggerZones$ Battlefield | "
                "Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"emblem", "Name:Test Emblem\nManaCost:2\nTypes:Sorcery\nA:SP$ Effect | Triggers$ Combat | Duration$ Permanent\n"
               "SVar:Combat:Mode$ Phase | Phase$ BeginCombat | ValidPlayer$ You | TriggerZones$ Command | "
               "Execute$ Heal\nSVar:Heal:DB$ GainLife | Defined$ You | LifeAmount$ 2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    // P5c: NotThisAbility$ -- the permanent this trigger returns must not set it off again.
    {"phoenix", "Name:Test Phoenix\nManaCost:3 R\nTypes:Creature Phoenix\nPT:2/2\n"
                "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Permanent.YouCtrl | "
                "NotThisAbility$ True | TriggerZones$ Battlefield | Execute$ TrigLeave\n"
                "SVar:TrigLeave:DB$ ChangeZone | Defined$ Self | Origin$ Battlefield | Destination$ Exile | "
                "RememberChanged$ True | SubAbility$ DBReturn\n"
                "SVar:DBReturn:DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | Destination$ Battlefield\n"},
    {"kodama", "Name:Test Kodama\nManaCost:2\nTypes:Artifact\n"
               "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature.Other+YouCtrl | "
               "NotThisAbility$ True | TriggerZones$ Battlefield | Execute$ TrigReturn\n"
               "SVar:TrigReturn:DB$ ChangeZone | Defined$ TriggeredCard | Origin$ Battlefield | Destination$ Exile | "
               "RememberChanged$ True | SubAbility$ DBReturn\n"
               "SVar:DBReturn:DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | Destination$ Battlefield\n"},
    {"handgate", "Name:Test Hand Gate\nManaCost:2\nTypes:Artifact\n"
                 "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | "
                 "IsPresent$ Card.ControlledBy TriggeredPlayer | PresentZone$ Hand | PresentCompare$ EQ0 | "
                 "Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"exilegate", "Name:Test Exile Gate\nManaCost:2\nTypes:Artifact\n"
                  "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Exile | "
                  "IsPresent$ Card.Self+counters_GE1_DELAY | PresentZone$ Exile | Execute$ TrigLife\n"
                  "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"gravegate", "Name:Test Grave Gate\nManaCost:2\nTypes:Artifact\n"
                  "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | "
                  "IsPresent$ Card.YouOwn | PresentZone$ Graveyard | PresentPlayer$ You | PresentCompare$ GE1 | "
                  "Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"descent", "Name:Test Descent\nManaCost:2\nTypes:Artifact\n"
                "T:Mode$ Phase | Phase$ End of Turn | ValidPlayer$ You.descended | TriggerZones$ Battlefield | "
                "Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"czsvar", "Name:Test CZ Svar\nManaCost:2\nTypes:Artifact\n"
               "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature | "
               "CheckSVar$ X | SVarCompare$ GE2 | TriggerZones$ Battlefield | Execute$ TrigLife\n"
               "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\nSVar:X:Count$Valid Land.YouCtrl\n"},
    {"solvedgate", "Name:Test Solved Gate\nManaCost:2\nTypes:Enchantment Case\n"
                   "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | "
                   "IsPresent$ Card.Self+!IsSolved | Execute$ TrigLife\n"
                   "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Puzzle Box", "Test Bell",       "Test Bell",        "Test Clock",      "Test Watchman",
          "Test Herald",     "Test Odd",        "Test Sweeper",     "Test Swarm Bell", "Test Gated",
          "Test Landgate",   "Test History",    "Test Bear",        "Test Bear",       "Test Morbid",
          "Test Tax",        "Test Quest",      "Test AnyLifeLost", "Test Leftgrave",  "Test Anvil",
          "Test Granter",    "Test Dance",      "Test Emblem",      "Test Phoenix",    "Test Kodama",
          "Test Hand Gate",  "Test Exile Gate", "Test Grave Gate",  "Test Descent",    "Test CZ Svar",
          "Test Solved Gate"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class PhaseTriggersTest : public ::testing::Test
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
        server.library.addScript("swarm", QString::fromStdString(kSwarm));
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

    /// Moves the first card called @p name from the library to @p player's battlefield, outside any command.
    static Server_Card *put(Server_Player *player, const QString &name)
    {
        const QList<Server_Card *> deck = zone(player, ZoneNames::DECK)->getCards();
        for (int i = 0; i < deck.size(); ++i) {
            if (deck[i]->getName() == name) {
                const QList<Server_Card *> before = zone(player, ZoneNames::TABLE)->getCards();
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(
                    player->moveCard(ges, zone(player, ZoneNames::DECK), {&move}, zone(player, ZoneNames::TABLE), 0, 0),
                    Response::RespOk);
                for (Server_Card *card : zone(player, ZoneNames::TABLE)->getCards()) {
                    if (!before.contains(card)) {
                        return card;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Moves the first card called @p name from the library or hand to @p to (a zone name), outside any command.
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

    /// A client's Command_MoveCard of @p cards in one command, from @p from to the same player's @p to. Only a move
    /// inside a command offers the enters triggers it causes.
    Response::ResponseCode
    moveCmd(Server_Player *player, const QList<Server_Card *> &cards, const char *from, const char *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        for (const Server_Card *card : cards) {
            cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        }
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        GameEventStorage ges;
        return player->processGameCommand(command, rc, ges);
    }

    Response::ResponseCode phase(Server_Player *player, int newPhase)
    {
        GameCommand command;
        command.MutableExtension(Command_SetActivePhase::ext)->set_phase(newPhase);
        GameEventStorage ges;
        passAsJudge(command, ges);
        return player->processGameCommand(command, rc, ges);
    }

    Response::ResponseCode setStops(Server_Player *player, quint32 mask)
    {
        GameCommand command;
        command.MutableExtension(Command_SetPhaseStops::ext)->set_phase_mask(mask);
        GameEventStorage ges;
        return player->processGameCommand(command, rc, ges);
    }

    int stopCount(int who) const
    {
        return int(uis[who]->notices.count(int(Event_GameLogNotice::PHASE_STOP)));
    }

    int totalNotices() const
    {
        int total = 0;
        for (auto *ui : uis) {
            total += ui->notices.size();
        }
        return total;
    }

    Response::ResponseCode nextTurn(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_NextTurn::ext);
        GameEventStorage ges;
        passAsJudge(command, ges);
        return player->processGameCommand(command, rc, ges);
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

    int noticeCount(Event_GameLogNotice::NoticeType type) const
    {
        return int(uis[0]->notices.count(int(type)));
    }
};

TEST_F(PhaseTriggersTest, UpkeepOffersOnceOnTheControllersStackAndResolves)
{
    startGame();
    Server_Card *bell = put(players[0], "Test Bell");
    ASSERT_EQ(phase(players[0], 1), Response::RespOk);
    QList<Server_Card *> tokens = offers(players[0]);
    ASSERT_EQ(tokens.size(), 1);
    EXPECT_EQ(tokens[0]->getName(), "Test Bell");
    EXPECT_EQ(tokens[0]->getOfferedTrigger(), 0);
    EXPECT_EQ(tokens[0]->getOfferedTriggerSource(), bell);
    EXPECT_EQ(noticeCount(Event_GameLogNotice::TRIGGER_OFFERED), 1);
    EXPECT_TRUE(offers(players[1]).isEmpty());

    // Going on and back to upkeep in the same turn offers nothing more.
    ASSERT_EQ(phase(players[0], 2), Response::RespOk);
    ASSERT_EQ(phase(players[0], 1), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1);

    const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
    Command_ResolveCard cmd;
    cmd.set_card_id(tokens[0]->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore + 1);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(PhaseTriggersTest, EachExtraUpkeepOffersItsTriggersAgain)
{
    // Obeka, Splitter of Seconds (#730): extra upkeeps after combat are new steps, so upkeep triggers fire in each.
    startGame();
    put(players[0], "Test Bell");
    ASSERT_EQ(phase(players[0], 1), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(phase(players[0], 8), Response::RespOk); // end of combat
    game->addExtraPhase(8, 1, 1, -1, 2);

    ASSERT_EQ(phase(players[0], 9), Response::RespOk);
    EXPECT_EQ(game->getActivePhase(), 1);
    EXPECT_EQ(offers(players[0]).size(), 2);
    ASSERT_EQ(phase(players[0], 2), Response::RespOk);
    EXPECT_EQ(game->getActivePhase(), 1); // the second extra upkeep
    EXPECT_EQ(offers(players[0]).size(), 3);
    ASSERT_EQ(phase(players[0], 2), Response::RespOk);
    EXPECT_EQ(game->getActivePhase(), 9); // back to where combat was headed
    EXPECT_EQ(offers(players[0]).size(), 3);
}

TEST_F(PhaseTriggersTest, SkippingAheadOffersThePhasesInBetweenInOrder)
{
    startGame();
    put(players[0], "Test Clock");
    put(players[0], "Test Bell");
    ASSERT_EQ(phase(players[0], 3), Response::RespOk);
    const QList<Server_Card *> tokens = offers(players[0]);
    ASSERT_EQ(tokens.size(), 2);
    EXPECT_EQ(tokens[0]->getName(), "Test Bell") << "upkeep before draw";
    EXPECT_EQ(tokens[1]->getName(), "Test Clock");
}

TEST_F(PhaseTriggersTest, PlayerFiltersAndTheNextTurn)
{
    startGame();
    put(players[0], "Test Bell");
    put(players[1], "Test Watchman");
    put(players[2], "Test Clock");

    ASSERT_EQ(phase(players[0], 2), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1) << "your upkeep";
    EXPECT_EQ(offers(players[2]).size(), 1) << "each player's draw step";
    ASSERT_EQ(phase(players[0], 10), Response::RespOk);
    EXPECT_EQ(offers(players[1]).size(), 1) << "an opponent's end step";

    ASSERT_EQ(nextTurn(players[0]), Response::RespOk);
    ASSERT_EQ(game->getActivePlayer(), players[1]->getPlayerId());
    EXPECT_EQ(offers(players[1]).size(), 1) << "the end step was already offered";
    ASSERT_EQ(phase(players[1], 10), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1) << "not player 0's upkeep";
    EXPECT_EQ(offers(players[1]).size(), 1) << "the watchman's own end step";
    EXPECT_EQ(offers(players[2]).size(), 2) << "the draw step again, on the next turn";
}

TEST_F(PhaseTriggersTest, NextTurnOffersTheSkippedPhasesOfTheOutgoingPlayer)
{
    startGame();
    put(players[0], "Test Herald");
    put(players[1], "Test Watchman");
    ASSERT_EQ(phase(players[0], 3), Response::RespOk);
    // G3 (player report #1222): the pass halts at the beginning of combat, where its trigger went on the stack.
    ASSERT_EQ(nextTurn(players[0]), Response::RespOk);
    EXPECT_EQ(game->getActivePlayer(), players[0]->getPlayerId()) << "the pass stopped, the turn did not change";
    EXPECT_EQ(game->getActivePhase(), 4);
    EXPECT_EQ(offers(players[0]).size(), 1) << "beginning of combat was passed through";
    EXPECT_TRUE(offers(players[1]).isEmpty());
    // Passing again goes on: the end step is still offered for the outgoing player.
    ASSERT_EQ(nextTurn(players[0]), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1);
    EXPECT_EQ(offers(players[1]).size(), 1) << "player 0's end step";
}

TEST_F(PhaseTriggersTest, PassHaltsAtEachPhaseWithATriggerAndOnlyOncePerPhase)
{
    startGame();
    put(players[0], "Test Herald");
    put(players[1], "Test Watchman"); // fires on the end step of player 0's turn
    ASSERT_EQ(phase(players[0], 3), Response::RespOk);
    ASSERT_EQ(nextTurn(players[0]), Response::RespOk);
    EXPECT_EQ(game->getActivePhase(), 4) << "beginning of combat";
    ASSERT_EQ(nextTurn(players[0]), Response::RespOk);
    EXPECT_EQ(game->getActivePhase(), 10) << "the end step, past the phases with nothing to offer";
    EXPECT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    EXPECT_EQ(offers(players[0]).size(), 1);
    EXPECT_EQ(offers(players[1]).size(), 1);
    ASSERT_EQ(nextTurn(players[0]), Response::RespOk);
    EXPECT_EQ(game->getActivePlayer(), players[1]->getPlayerId()) << "nothing left to stop at: the turn passes";
}

TEST_F(PhaseTriggersTest, PassHaltsForAPhaseTriggerAStaticGrants)
{
    startGame();
    put(players[0], "Test Bell"); // its printed trigger is for the upkeep only
    put(players[0], "Test Granter");
    ASSERT_EQ(phase(players[0], 3), Response::RespOk);
    ASSERT_EQ(nextTurn(players[0]), Response::RespOk);
    EXPECT_EQ(game->getActivePlayer(), players[0]->getPlayerId()) << "the granted trigger stopped the pass";
    EXPECT_EQ(game->getActivePhase(), 4);
    EXPECT_FALSE(offers(players[0]).isEmpty());
}

TEST_F(PhaseTriggersTest, PassHaltsForAPhaseTriggerAnEffectHolds)
{
    startGame();
    Server_Card *source = put(players[0], "Test Emblem"); // stands in for the spell that made the emblem
    EffectStatic emblem;
    emblem.controllerId = players[0]->getPlayerId();
    emblem.sourcePlayerId = players[0]->getPlayerId();
    emblem.sourceCardId = source->getId();
    emblem.sourceCard = source;
    emblem.triggers = {QStringLiteral("Combat")};
    emblem.duration = serverrules::Duration::permanent();
    game->addEffectStatic(emblem);
    ASSERT_EQ(phase(players[0], 3), Response::RespOk);
    ASSERT_EQ(nextTurn(players[0]), Response::RespOk);
    EXPECT_EQ(game->getActivePlayer(), players[0]->getPlayerId()) << "the emblem's trigger stopped the pass";
    EXPECT_EQ(game->getActivePhase(), 4);
    EXPECT_FALSE(offers(players[0]).isEmpty());
    ASSERT_EQ(nextTurn(players[0]), Response::RespOk);
    EXPECT_EQ(game->getActivePlayer(), players[1]->getPlayerId()) << "passing again goes on";
}

TEST_F(PhaseTriggersTest, PassWithoutATriggerStillPassesTheTurn)
{
    startGame();
    ASSERT_EQ(phase(players[0], 3), Response::RespOk);
    ASSERT_EQ(nextTurn(players[0]), Response::RespOk);
    EXPECT_EQ(game->getActivePlayer(), players[1]->getPlayerId());
    EXPECT_TRUE(offers(players[0]).isEmpty());
    EXPECT_TRUE(offers(players[1]).isEmpty());
}

TEST_F(PhaseTriggersTest, PassWithAutomationOffDoesNotHaltForTriggers)
{
    startGame(false);
    put(players[0], "Test Herald");
    ASSERT_EQ(phase(players[0], 3), Response::RespOk);
    ASSERT_EQ(nextTurn(players[0]), Response::RespOk);
    EXPECT_EQ(game->getActivePlayer(), players[1]->getPlayerId());
}

TEST_F(PhaseTriggersTest, NoOfferWithoutTheFlag)
{
    startGame(false);
    put(players[0], "Test Bell");
    ASSERT_EQ(phase(players[0], 10), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(PhaseTriggersTest, NoOfferForFaceDownUnsupportedChainsOrCleanup)
{
    startGame();
    Server_Card *bell = put(players[0], "Test Bell");
    bell->setFaceDown(true);
    put(players[0], "Test Odd");
    put(players[0], "Test Sweeper");
    ASSERT_EQ(phase(players[0], 10), Response::RespOk);
    ASSERT_EQ(nextTurn(players[0]), Response::RespOk);
    // Test Bell is face-down so no offer; Test Odd has an unsupported ability (Bogus).
    // Test Sweeper has a Cleanup trigger which IS now offered (phase 11 is supported).
    auto p0offers = offers(players[0]);
    EXPECT_EQ(p0offers.size(), 1);
    EXPECT_EQ(p0offers.first()->getName(), QStringLiteral("Test Sweeper"));
}

TEST_F(PhaseTriggersTest, FloodCapLimitsOneTransition)
{
    startGame();
    put(players[0], "Test Swarm Bell");
    ASSERT_EQ(phase(players[0], 1), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 25);
    EXPECT_EQ(noticeCount(Event_GameLogNotice::TRIGGER_FLOOD_CAPPED), 1);
}

TEST_F(PhaseTriggersTest, EmptyPhasesAndFalseConditionsSendNothing)
{
    startGame();
    put(players[0], "Test Gated"); // IsPresent$ Creature.YouCtrl: no creature, so never offered, and no notice
    const int before = totalNotices();
    for (int p = 1; p <= 10; ++p) {
        ASSERT_EQ(phase(players[0], p), Response::RespOk);
    }
    ASSERT_EQ(nextTurn(players[0]), Response::RespOk);
    EXPECT_EQ(totalNotices(), before);
    for (auto *player : players) {
        EXPECT_TRUE(offers(player).isEmpty());
    }
}

TEST_F(PhaseTriggersTest, StopOnAnEmptyPhaseNotifiesTheStopperAndTheActivePlayerOncePerTurn)
{
    startGame();
    ASSERT_EQ(setStops(players[1], 1u << 4), Response::RespOk);
    EXPECT_EQ(game->getPhaseStops(players[1]->getPlayerId()), 1u << 4);
    ASSERT_EQ(phase(players[0], 3), Response::RespOk);
    EXPECT_EQ(stopCount(1), 0);
    ASSERT_EQ(phase(players[0], 4), Response::RespOk);
    EXPECT_EQ(stopCount(0), 1) << "the active player";
    EXPECT_EQ(stopCount(1), 1) << "the stopper";
    EXPECT_EQ(stopCount(2), 0);
    EXPECT_TRUE(offers(players[1]).isEmpty()) << "nothing triggers, so no offer";

    // Back and forth in the same turn: once.
    ASSERT_EQ(phase(players[0], 3), Response::RespOk);
    ASSERT_EQ(phase(players[0], 4), Response::RespOk);
    EXPECT_EQ(stopCount(1), 1);

    // The next turn stops again; the active player moving on was never blocked.
    ASSERT_EQ(nextTurn(players[0]), Response::RespOk);
    ASSERT_EQ(phase(players[1], 4), Response::RespOk);
    EXPECT_EQ(stopCount(1), 2);
    EXPECT_EQ(stopCount(0), 1) << "player 1 is the stopper and the active player: one notice, player 0 gets none";
}

TEST_F(PhaseTriggersTest, SkippingAheadPassesThroughStopsAndClearingStopsStopsThem)
{
    startGame();
    ASSERT_EQ(setStops(players[2], (1u << 2) | (1u << 6)), Response::RespOk);
    ASSERT_EQ(phase(players[0], 7), Response::RespOk);
    EXPECT_EQ(stopCount(2), 2);
    ASSERT_EQ(setStops(players[2], 0), Response::RespOk);
    EXPECT_EQ(game->getPhaseStops(players[2]->getPlayerId()), 0u);
    ASSERT_EQ(nextTurn(players[0]), Response::RespOk);
    ASSERT_EQ(phase(players[1], 7), Response::RespOk);
    EXPECT_EQ(stopCount(2), 2);
}

TEST_F(PhaseTriggersTest, PassingTheTurnFromMainTwoStillStopsAtTheEndStepOnce)
{
    startGame();
    ASSERT_EQ(setStops(players[1], 1u << 10), Response::RespOk);
    ASSERT_EQ(phase(players[0], 9), Response::RespOk);
    EXPECT_EQ(stopCount(1), 0);
    // STOP-ON-PASS (#293): the pass halts at the end step player 1 has a stop on; the next pass goes through.
    ASSERT_EQ(nextTurn(players[0]), Response::RespOk);
    EXPECT_EQ(stopCount(1), 1) << "the end step the pass halted at";
    EXPECT_EQ(stopCount(0), 1);
    ASSERT_EQ(nextTurn(players[0]), Response::RespOk);
    EXPECT_EQ(stopCount(1), 1) << "the end step stops once per turn";

    // Reaching the end step first and then passing sends it only once.
    ASSERT_EQ(phase(players[1], 10), Response::RespOk);
    EXPECT_EQ(stopCount(1), 2);
    ASSERT_EQ(nextTurn(players[1]), Response::RespOk);
    EXPECT_EQ(stopCount(1), 2);
}

TEST_F(PhaseTriggersTest, StopsWorkWithAutomationOff)
{
    startGame(false);
    ASSERT_EQ(setStops(players[1], 1u << 1), Response::RespOk);
    ASSERT_EQ(phase(players[0], 1), Response::RespOk);
    EXPECT_EQ(stopCount(1), 1);
    EXPECT_EQ(stopCount(0), 1);
}

TEST_F(PhaseTriggersTest, CheckSVarFalseIsNotOfferedAndTrueIs)
{
    startGame();
    put(players[0], "Test Landgate");
    put(players[0], "Forest");
    ASSERT_EQ(phase(players[0], 1), Response::RespOk); // one land: X is 1, GE2 fails
    EXPECT_TRUE(offers(players[0]).isEmpty());
    EXPECT_EQ(noticeCount(Event_GameLogNotice::TRIGGER_OFFERED), 0);
    ASSERT_EQ(nextTurn(players[0]), Response::RespOk);
    ASSERT_EQ(nextTurn(players[1]), Response::RespOk);
    put(players[0], "Forest"); // two lands before the turn comes round: the turn's own hop to upkeep offers it
    ASSERT_EQ(nextTurn(players[2]), Response::RespOk);
    ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    ASSERT_EQ(game->getActivePhase(), 1);
    ASSERT_EQ(offers(players[0]).size(), 1);
}

TEST_F(PhaseTriggersTest, CheckSVarIsCheckedAgainOnResolution)
{
    startGame();
    put(players[0], "Test Landgate");
    Server_Card *first = put(players[0], "Forest");
    put(players[0], "Forest");
    ASSERT_EQ(phase(players[0], 1), Response::RespOk);
    const QList<Server_Card *> tokens = offers(players[0]);
    ASSERT_EQ(tokens.size(), 1);
    // A land leaves before the trigger resolves: the condition is false, so nothing happens.
    {
        CardToMove move;
        move.set_card_id(first->getId());
        GameEventStorage ges;
        ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::TABLE), {&move},
                                       zone(players[0], ZoneNames::GRAVE), 0, 0),
                  Response::RespOk);
    }
    const int life = players[0]->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    Command_ResolveCard cmd;
    cmd.set_card_id(tokens[0]->getId());
    GameEventStorage ges;
    players[0]->cmdResolveCard(cmd, rc, ges);
    EXPECT_EQ(players[0]->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount(), life);
}

TEST_F(PhaseTriggersTest, CheckSVarOnThisTurnHistoryIsSupportedAndGatesTheOffer)
{
    for (const char *name : {"Test History", "Test Morbid"}) {
        const auto found = server.library.find(name);
        ASSERT_TRUE(found);
        const rules::FaceSupport support = rules::checkSupport(found.script->faces[found.face]);
        for (const rules::AbilitySupport &a : support.abilities) {
            if (a.source == QLatin1String("T:0")) {
                EXPECT_FALSE(a.reasons.contains(QStringLiteral("trigger-param:Phase.CheckSVar"))) << name;
            }
        }
    }
    startGame();
    put(players[0], "Test History");
    ASSERT_EQ(phase(players[0], 10), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()); // no life gained this turn: X is 0
}

TEST_F(PhaseTriggersTest, LifeGainedThisTurnOpensTheGate)
{
    startGame();
    put(players[0], "Test History");
    Command_IncCounter cmd;
    cmd.set_counter_id(Server_Player::LIFE_COUNTER_ID);
    cmd.set_delta(3);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdIncCounter(cmd, rc, ges), Response::RespOk);
    ASSERT_EQ(phase(players[0], 10), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(PhaseTriggersTest, MorbidGateOpensOnlyAfterACreatureDied)
{
    startGame();
    put(players[0], "Test Morbid");
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    ASSERT_EQ(phase(players[0], 10), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()); // nothing died yet
    ASSERT_EQ(nextTurn(players[0]), Response::RespOk);
    ASSERT_EQ(nextTurn(players[1]), Response::RespOk);
    ASSERT_EQ(nextTurn(players[2]), Response::RespOk);
    CardToMove move;
    move.set_card_id(bear->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::TABLE), {&move}, zone(players[0], ZoneNames::GRAVE),
                                   0, 0),
              Response::RespOk);
    ASSERT_EQ(phase(players[0], 10), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(PhaseTriggersTest, HighestOpponentLandCountGatesTheOffer)
{
    startGame();
    put(players[0], "Test Tax");
    put(players[0], "Forest");
    put(players[1], "Forest");
    ASSERT_EQ(phase(players[0], 1), Response::RespOk); // equal lands: no trigger, no offer
    EXPECT_TRUE(offers(players[0]).isEmpty());
    EXPECT_EQ(noticeCount(Event_GameLogNotice::TRIGGER_OFFERED), 0);
    ASSERT_EQ(nextTurn(players[0]), Response::RespOk);
    ASSERT_EQ(nextTurn(players[1]), Response::RespOk);
    put(players[2], "Forest"); // the second opponent now controls more than you
    put(players[2], "Forest");
    ASSERT_EQ(nextTurn(players[2]), Response::RespOk); // the turn's own hop to upkeep offers it
    ASSERT_EQ(game->getActivePhase(), 1);
    const QList<Server_Card *> tokens = offers(players[0]);
    ASSERT_EQ(tokens.size(), 1);
    // The count is read again on resolution: that opponent's lands leave, so nothing happens.
    while (!zone(players[2], ZoneNames::TABLE)->getCards().isEmpty()) {
        CardToMove move;
        move.set_card_id(zone(players[2], ZoneNames::TABLE)->getCards().first()->getId());
        GameEventStorage ges;
        ASSERT_EQ(players[2]->moveCard(ges, zone(players[2], ZoneNames::TABLE), {&move},
                                       zone(players[2], ZoneNames::GRAVE), 0, 0),
                  Response::RespOk);
    }
    const int life = players[0]->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    Command_ResolveCard cmd;
    cmd.set_card_id(tokens[0]->getId());
    GameEventStorage ges;
    players[0]->cmdResolveCard(cmd, rc, ges);
    EXPECT_EQ(players[0]->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount(), life);
}

TEST_F(PhaseTriggersTest, HighestOpponentLifeLostGatesTheOffer)
{
    startGame();
    put(players[0], "Test Quest");
    ASSERT_EQ(phase(players[0], 9), Response::RespOk);
    ASSERT_EQ(phase(players[0], 10), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()); // nobody lost life
    ASSERT_EQ(nextTurn(players[0]), Response::RespOk);
    ASSERT_EQ(nextTurn(players[1]), Response::RespOk);
    ASSERT_EQ(nextTurn(players[2]), Response::RespOk);
    Command_IncCounter cmd;
    cmd.set_counter_id(Server_Player::LIFE_COUNTER_ID);
    cmd.set_delta(-2);
    GameEventStorage ges;
    ASSERT_EQ(players[1]->cmdIncCounter(cmd, rc, ges), Response::RespOk);
    ASSERT_EQ(phase(players[0], 10), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(PhaseTriggersTest, HighestAnyPlayerLifeLostGatesTheOffer)
{
    startGame();
    put(players[0], "Test AnyLifeLost");

    // Two players each losing 2 life does not reach 4 for any single player.
    Command_IncCounter lose2;
    lose2.set_counter_id(Server_Player::LIFE_COUNTER_ID);
    lose2.set_delta(-2);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdIncCounter(lose2, rc, ges), Response::RespOk);
    ASSERT_EQ(players[1]->cmdIncCounter(lose2, rc, ges), Response::RespOk);
    ASSERT_EQ(phase(players[0], 10), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());

    // Next turn: controller loses 4 life -> offered at end step.
    ASSERT_EQ(nextTurn(players[0]), Response::RespOk);
    Command_IncCounter lose4;
    lose4.set_counter_id(Server_Player::LIFE_COUNTER_ID);
    lose4.set_delta(-4);
    ASSERT_EQ(players[0]->cmdIncCounter(lose4, rc, ges), Response::RespOk);
    ASSERT_EQ(phase(players[1], 10), Response::RespOk);
    QList<Server_Card *> offered = offers(players[0]);
    ASSERT_EQ(offered.size(), 1);

    Command_ResolveCard resolve;
    resolve.set_card_id(offered[0]->getId());
    ASSERT_EQ(players[0]->cmdResolveCard(resolve, rc, ges), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());

    // Next turn: an opponent loses 4 life -> offered at end step.
    ASSERT_EQ(nextTurn(players[1]), Response::RespOk);
    ASSERT_EQ(players[1]->cmdIncCounter(lose4, rc, ges), Response::RespOk);
    ASSERT_EQ(phase(players[2], 10), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(PhaseTriggersTest, RealCardPhaseGatesAreSupported)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    if (folder.isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    for (const char *file : {"l/land_tax.txt", "b/bloodchief_ascension.txt", "d/defense_of_the_heart.txt",
                             "c/candlegrove_witch.txt", "a/axavar_fate_thief.txt", "g/gau_feral_youth.txt",
                             "y/yshtola_nights_blessed.txt", "k/knight_of_the_ebon_legion.txt"}) {
        QFile f(folder + "/" + file);
        ASSERT_TRUE(f.open(QIODevice::ReadOnly)) << file;
        server.library.addScript(file, QString::fromUtf8(f.readAll()));
    }
    for (const char *name : {"Land Tax", "Bloodchief Ascension", "Defense of the Heart", "Candlegrove Witch",
                             "Axavar, Fate Thief", "Gau, Feral Youth"}) {
        const auto found = server.library.find(name);
        ASSERT_TRUE(found) << name;
        const rules::FaceSupport support = rules::checkSupport(found.script->faces[found.face]);
        for (const rules::AbilitySupport &a : support.abilities) {
            EXPECT_FALSE(a.reasons.contains(QStringLiteral("trigger-param:Phase.CheckSVar"))) << name;
        }
    }
    for (const char *name : {"Y'shtola, Night's Blessed", "Knight of the Ebon Legion"}) {
        const auto found = server.library.find(name);
        ASSERT_TRUE(found) << name;
        const rules::FaceSupport support = rules::checkSupport(found.script->faces[found.face]);
        for (const rules::AbilitySupport &a : support.abilities) {
            EXPECT_TRUE(a.reasons.isEmpty()) << name << ": " << a.reasons.join(", ").toStdString();
        }
    }
}

TEST_F(PhaseTriggersTest, LeftGraveyardGateOpensOnlyAfterACardLeft)
{
    startGame();
    put(players[0], "Test Leftgrave");
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    CardToMove toGrave;
    toGrave.set_card_id(bear->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::TABLE), {&toGrave},
                                   zone(players[0], ZoneNames::GRAVE), 0, 0),
              Response::RespOk);
    ASSERT_EQ(phase(players[0], 10), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()); // it entered the graveyard, none left
    ASSERT_EQ(nextTurn(players[0]), Response::RespOk);
    ASSERT_EQ(nextTurn(players[1]), Response::RespOk);
    ASSERT_EQ(nextTurn(players[2]), Response::RespOk);
    CardToMove toExile;
    toExile.set_card_id(zone(players[0], ZoneNames::GRAVE)->getCards().first()->getId());
    ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::GRAVE), {&toExile},
                                   zone(players[0], ZoneNames::EXILE), 0, 0),
              Response::RespOk);
    ASSERT_EQ(phase(players[0], 10), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(PhaseTriggersTest, CheckSVarOffersNothingWithoutTheFlag)
{
    startGame(false);
    put(players[0], "Test Landgate");
    put(players[0], "Forest");
    put(players[0], "Forest");
    ASSERT_EQ(phase(players[0], 1), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

// Defined$ TriggeredPlayer on a Phase trigger names the player whose turn it is (Nekusar, the Mindrazer).
TEST_F(PhaseTriggersTest, TriggeredPlayerIsTheTurnPlayerOfTheDrawStep)
{
    startGame();
    put(players[0], "Test Anvil");
    ASSERT_EQ(nextTurn(players[0]), Response::RespOk); // halts at the draw step (G3)
    ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    ASSERT_EQ(nextTurn(players[0]), Response::RespOk);
    ASSERT_EQ(game->getActivePlayer(), players[1]->getPlayerId());
    ASSERT_EQ(phase(players[1], 2), Response::RespOk);
    const QList<Server_Card *> tokens = offers(players[0]);
    ASSERT_EQ(tokens.size(), 2) << "the outgoing turn's draw step, then this one";

    const int handOwner = zone(players[0], ZoneNames::HAND)->getCards().size();
    const int handTurnPlayer = zone(players[1], ZoneNames::HAND)->getCards().size();
    Command_ResolveCard cmd;
    cmd.set_card_id(tokens[1]->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), handTurnPlayer + 1);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handOwner);
}

// Dance of the Dead shape: the Aura's controller differs from the enchanted permanent's controller, and the upkeep
// offer goes to the latter (the turn player), not to the Aura's controller.
TEST_F(PhaseTriggersTest, EnchantedControllerDeciderGetsTheUpkeepOfferNotTheAurasController)
{
    startGame();
    Server_Card *aura = put(players[0], "Test Dance");
    Server_Card *host = put(players[1], "Forest");
    ASSERT_NE(aura, nullptr);
    ASSERT_NE(host, nullptr);
    Command_AttachCard attachCmd;
    attachCmd.set_start_zone(ZoneNames::TABLE);
    attachCmd.set_card_id(aura->getId());
    attachCmd.set_target_player_id(players[1]->getPlayerId());
    attachCmd.set_target_zone(ZoneNames::TABLE);
    attachCmd.set_target_card_id(host->getId());
    {
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdAttachCard(attachCmd, rc, ges), Response::RespOk);
    }
    ASSERT_EQ(nextTurn(players[0]), Response::RespOk);
    ASSERT_EQ(game->getActivePlayer(), players[1]->getPlayerId());
    ASSERT_EQ(phase(players[1], 1), Response::RespOk);

    const QList<Server_Card *> tokens = offers(players[1]);
    ASSERT_EQ(tokens.size(), 1) << "the enchanted creature's controller (the turn player) holds the offer";
    EXPECT_EQ(tokens[0]->getOfferedTriggerSource(), aura);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "the Aura's controller is not asked";
    EXPECT_TRUE(offers(players[2]).isEmpty());
}

// Teferi's Puzzle Box on another player's draw step: that player's hand goes under their library, in the order they
// pick, and they draw that many. An empty hand draws nothing.
TEST_F(PhaseTriggersTest, PuzzleBoxTurnsTheTurnPlayersHandOver)
{
    for (const int handSize : {3, 0}) {
        startGame();
        put(players[0], "Test Puzzle Box");
        Server_CardZone *hand = zone(players[1], ZoneNames::HAND);
        Server_CardZone *deck = zone(players[1], ZoneNames::DECK);
        const auto empty = [&] {
            while (!hand->getCards().isEmpty()) {
                CardToMove move;
                move.set_card_id(hand->getCards().first()->getId());
                GameEventStorage ges;
                ASSERT_EQ(players[1]->moveCard(ges, hand, {&move}, deck, -1, 0), Response::RespOk);
            }
        };
        ASSERT_EQ(nextTurn(players[0]), Response::RespOk);
        if (game->getActivePlayer() == 0) {
            ASSERT_EQ(nextTurn(players[0]), Response::RespOk); // halted at a phase with a trigger
        }
        ASSERT_EQ(game->getActivePlayer(), 1);
        empty();
        for (int i = 0; i < handSize; ++i) {
            place(players[1], "Forest", ZoneNames::HAND);
        }
        ASSERT_EQ(hand->getCards().size(), handSize);
        const QList<Server_Card *> before = hand->getCards();
        const QList<Server_Card *> library = deck->getCards();
        const int mine = zone(players[0], ZoneNames::HAND)->getCards().size();
        ASSERT_EQ(phase(players[1], 2), Response::RespOk);
        Server_Card *token = nullptr;
        for (Server_Card *each : offers(players[0])) {
            token = each; // the newest one: this draw step's
        }
        ASSERT_NE(token, nullptr);
        const int drawn = hand->getCards().size() - handSize; // the turn's own draw, if the server made it
        Command_ResolveCard cmd;
        cmd.set_card_id(token->getId());
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
        ASSERT_EQ(game->getPendingResolve() != nullptr, handSize > 0) << "only a hand of cards has an order";
        if (const PendingResolve *pending = game->getPendingResolve()) {
            EXPECT_EQ(pending->responderId, players[1]->getPlayerId()) << "the hand's owner picks the order";
            Command_PromptResponse reply;
            reply.set_prompt_id(pending->promptId);
            for (int i = pending->spec.options.size() - 1; i >= 0; --i) {
                reply.add_option(i);
            }
            GameEventStorage done;
            ASSERT_EQ(players[1]->cmdPromptResponse(reply, rc, done), Response::RespOk);
        }
        EXPECT_EQ(game->getPendingResolve(), nullptr);
        ASSERT_EQ(hand->getCards().size(), handSize + drawn);
        for (Server_Card *each : before) {
            EXPECT_FALSE(hand->getCards().contains(each)) << "the old hand is under the library";
        }
        for (Server_Card *each : hand->getCards()) {
            EXPECT_TRUE(library.contains(each));
        }
        EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), mine);
        const QList<Server_Card *> bottom = deck->getCards().mid(deck->getCards().size() - handSize);
        const QList<Server_Card *> reversed(before.crbegin(), before.crend());
        EXPECT_EQ(bottom, reversed) << "in the order picked";
        if (handSize > 0) {
            Command_UndoResolve undo;
            GameEventStorage undoGes;
            ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, undoGes), Response::RespOk);
            for (Server_Card *each : before) {
                EXPECT_TRUE(hand->getCards().contains(each));
            }
            EXPECT_EQ(hand->getCards().size(), handSize + drawn);
            EXPECT_EQ(deck->getCards(), library.mid(drawn)) << "the drawn cards are back on top";
        }
        delete game;
        game = nullptr;
    }
}

// P5c: NotThisAbility$ -- only `True` is read; anything else keeps the trigger manual.
TEST_F(PhaseTriggersTest, NotThisAbilityOnlyAcceptsTrue)
{
    const rules::TriggerSpec spec = rules::TriggerSpec::parse(rules::ScriptAbility::parse(
        "Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
        "NotThisAbility$ True | Execute$ X"));
    EXPECT_TRUE(spec.notThisAbility);
    EXPECT_TRUE(spec.unsupported.isEmpty()) << spec.unsupported.join(", ").toStdString();
    const rules::TriggerSpec bogus = rules::TriggerSpec::parse(rules::ScriptAbility::parse(
        "Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
        "NotThisAbility$ Maybe | Execute$ X"));
    EXPECT_FALSE(bogus.notThisAbility);
    EXPECT_TRUE(bogus.unsupported.contains(QStringLiteral("trigger-param:ChangesZone.NotThisAbility")));
}

// A card moved to the battlefield by something else still sets a NotThisAbility$ trigger off.
TEST_F(PhaseTriggersTest, NotThisAbilityKeepsEntriesFromOtherCauses)
{
    startGame();
    Server_Card *phoenix = place(players[0], "Test Phoenix", ZoneNames::HAND);
    ASSERT_NE(phoenix, nullptr);
    ASSERT_EQ(moveCmd(players[0], {phoenix}, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1) << "a move the trigger did not make still sets it off";
}

// The permanent this trigger returned does not set it off again (Kodama of the East Tree).
TEST_F(PhaseTriggersTest, NotThisAbilityDropsTheEntryItsOwnTriggerMade)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Kodama"), nullptr);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::HAND);
    ASSERT_NE(bear, nullptr);
    ASSERT_EQ(moveCmd(players[0], {bear}, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    const QList<Server_Card *> tokens = offers(players[0]);
    ASSERT_EQ(tokens.size(), 1) << "the bear entering sets the Kodama off";
    Command_ResolveCard cmd;
    cmd.set_card_id(tokens[0]->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "the bear its own trigger returned does not set it off again";
}

// ValidPlayer$ Player.controlsCard.IsRemembered: the turn player controls a card the Effect remembered.
TEST_F(PhaseTriggersTest, ControlsRememberedCardIsAPhasePlayerFilter)
{
    const rules::TriggerSpec spec = rules::TriggerSpec::parse(rules::ScriptAbility::parse(
        "Mode$ Phase | Phase$ Upkeep | ValidPlayer$ Player.controlsCard.IsRemembered | Execute$ X"));
    EXPECT_TRUE(spec.unsupported.isEmpty()) << spec.unsupported.join(", ").toStdString();
    const rules::TriggerEventRule *rule =
        rules::TriggerModeRegistry::instance().ruleFor(rules::TriggerSpec::Event::Phase);
    ASSERT_NE(rule, nullptr);
    rules::TriggerContext context;
    context.phase = 1;
    EXPECT_FALSE(rule->matches(spec, context));
    context.turnPlayerControlsRemembered = true;
    EXPECT_TRUE(rule->matches(spec, context));
}

// The server's ChangesZone NotThisAbility$ decision: only the resolve of that watcher's own trigger, and only
// for the card that resolve moved or made, is dropped.
TEST_F(PhaseTriggersTest, ResolveCausedEventMatchesOnlyTheOwnTriggerAndCard)
{
    ResolveRecord record;
    record.spellSnapshot.offeredTriggerSourceId = 5;
    ResolveUndoStep step;
    step.kind = ResolveUndoStep::Handler;
    step.cardId = 9;
    record.steps.append(step);
    EXPECT_TRUE(serverrules::resolveCausedEvent(record, 5, 9));
    EXPECT_FALSE(serverrules::resolveCausedEvent(record, 6, 9)) << "another source";
    EXPECT_FALSE(serverrules::resolveCausedEvent(record, 5, 10)) << "another card";
    ResolveRecord folded;
    folded.members.push_back(record);
    EXPECT_TRUE(serverrules::resolveCausedEvent(folded, 5, 9)) << "a folded member";

    ResolveRecord token;
    token.spellSnapshot.offeredTriggerSourceId = 5;
    ResolveUndoStep made;
    made.kind = ResolveUndoStep::CreateTokens;
    made.createdTokenIds = {12};
    token.steps.append(made);
    EXPECT_TRUE(serverrules::resolveCausedEvent(token, 5, 12)) << "a token the resolve made";
}

TEST_F(PhaseTriggersTest, HandZonePresenceCountsTheTurnPlayersHand)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Hand Gate"), nullptr);
    ASSERT_NE(place(players[0], "Forest", ZoneNames::HAND), nullptr);
    ASSERT_EQ(phase(players[0], 1), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "a non-empty hand is not EQ0";
}

TEST_F(PhaseTriggersTest, EmptyHandOpensTheHandZoneGate)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Hand Gate"), nullptr);
    while (!zone(players[0], ZoneNames::HAND)->getCards().isEmpty()) {
        CardToMove move;
        move.set_card_id(zone(players[0], ZoneNames::HAND)->getCards().first()->getId());
        GameEventStorage ges;
        ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::HAND), {&move},
                                       zone(players[0], ZoneNames::GRAVE), 0, 0),
                  Response::RespOk);
    }
    ASSERT_EQ(phase(players[0], 1), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(PhaseTriggersTest, ExileZonePresenceReadsTheSelfCardWithCounters)
{
    startGame();
    Server_Card *gate = place(players[0], "Test Exile Gate", ZoneNames::EXILE);
    ASSERT_NE(gate, nullptr);
    ASSERT_TRUE(gate->setCounterWithType(gate->counterIdForType(QStringLiteral("DELAY")), QStringLiteral("DELAY"), 1));
    ASSERT_EQ(phase(players[0], 1), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(PhaseTriggersTest, ExileZonePresenceWithoutTheCounterIsEmpty)
{
    startGame();
    ASSERT_NE(place(players[0], "Test Exile Gate", ZoneNames::EXILE), nullptr);
    ASSERT_EQ(phase(players[0], 1), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(PhaseTriggersTest, GraveyardPresenceCountsYourOwnCards)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Grave Gate"), nullptr);
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    CardToMove move;
    move.set_card_id(bear->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::TABLE), {&move}, zone(players[0], ZoneNames::GRAVE),
                                   0, 0),
              Response::RespOk);
    ASSERT_EQ(phase(players[0], 1), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(PhaseTriggersTest, DescendedGateStaysClosedWithoutAGraveyardCard)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Descent"), nullptr);
    ASSERT_EQ(phase(players[0], 10), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "nothing went to a graveyard this turn";
}

TEST_F(PhaseTriggersTest, DescendedGateOpensAfterAPermanentWentToYourGraveyard)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Descent"), nullptr);
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    CardToMove move;
    move.set_card_id(bear->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::TABLE), {&move}, zone(players[0], ZoneNames::GRAVE),
                                   0, 0),
              Response::RespOk);
    ASSERT_EQ(phase(players[0], 10), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(PhaseTriggersTest, ChangesZoneCheckSVarGatesTheEntryOffer)
{
    startGame();
    ASSERT_NE(put(players[0], "Test CZ Svar"), nullptr);
    ASSERT_NE(put(players[0], "Forest"), nullptr);
    Server_Card *first = place(players[0], "Test Bear", ZoneNames::HAND);
    ASSERT_NE(first, nullptr);
    ASSERT_EQ(moveCmd(players[0], {first}, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "one land is below GE2";
    ASSERT_NE(put(players[0], "Forest"), nullptr);
    Server_Card *second = place(players[0], "Test Bear", ZoneNames::HAND);
    ASSERT_NE(second, nullptr);
    ASSERT_EQ(moveCmd(players[0], {second}, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(PhaseTriggersTest, P5cSliceScriptsAreSupported)
{
    for (const char *name : {"Test Phoenix", "Test Kodama", "Test CZ Svar", "Test Hand Gate", "Test Exile Gate",
                             "Test Grave Gate", "Test Descent"}) {
        const auto found = server.library.find(name);
        ASSERT_TRUE(found) << name;
        const rules::FaceSupport support = rules::checkSupport(found.script->faces[found.face]);
        for (const rules::AbilitySupport &a : support.abilities) {
            EXPECT_TRUE(a.supported) << name << " " << a.source.toStdString() << ": "
                                     << a.reasons.join(", ").toStdString();
        }
    }
}

TEST_F(PhaseTriggersTest, SolvedCaseSelectorIsRead)
{
    const auto found = server.library.find("Test Solved Gate");
    ASSERT_TRUE(found);
    const rules::FaceSupport support = rules::checkSupport(found.script->faces[found.face]);
    bool refused = false;
    for (const rules::AbilitySupport &a : support.abilities) {
        if (a.source == QLatin1String("T:0")) {
            refused = !a.supported && !a.reasons.isEmpty();
        }
    }
    EXPECT_FALSE(refused) << "the solved designation is tracked on the Case permanent";
}

} // namespace

TEST(PhaseTriggerParse, EnchantedControllerDeciderIsTheTurnPlayerWhenValidPlayerIsTheSame)
{
    const rules::TriggerSpec spec = rules::TriggerSpec::parse(rules::ScriptAbility::parse(
        "Mode$ Phase | Phase$ Upkeep | ValidPlayer$ Player.EnchantedController | TriggerZones$ Battlefield | "
        "OptionalDecider$ EnchantedController | Execute$ TrigUntap"));
    EXPECT_TRUE(spec.unsupported.isEmpty()) << spec.unsupported.join(", ").toStdString();
    EXPECT_TRUE(spec.optional);
    EXPECT_EQ(spec.optionalDecider, rules::TriggerSpec::TriggerPlayer::TriggeredPlayer);
    EXPECT_EQ(spec.player, rules::TriggerSpec::PlayerFilter::EnchantedController);
}

TEST(PhaseTriggerParse, EnchantedControllerDeciderWithOtherValidPlayerKeepsItsReason)
{
    const rules::TriggerSpec spec = rules::TriggerSpec::parse(
        rules::ScriptAbility::parse("Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | "
                                    "OptionalDecider$ EnchantedController | Execute$ TrigUntap"));
    EXPECT_TRUE(spec.unsupported.contains(QStringLiteral("trigger-param:Phase.OptionalDecider")));
}
