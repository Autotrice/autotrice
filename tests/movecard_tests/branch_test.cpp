/** @file repeat_each_test.cpp
 *  @brief Tests for REPEAT-EACH: a RepeatEach over players runs its sub-ability chain once per player with that
 *         player standing in for Player.IsRemembered / Remembered, and PlayerCountRemembered amounts read that player.
 *         Scripts are made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_gap_recorder.h"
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
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every movecard test links it).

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

const char *kScripts[][2] = {
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"fork", "Name:Test Fork\nManaCost:B\nTypes:Sorcery\nA:SP$ Branch | BranchConditionSVar$ Crits | TrueSubAbility$ "
             "DBHit | FalseSubAbility$ DBGain | SubAbility$ DBTail\nSVar:Crits:Count$Valid "
             "Creature.YouCtrl\nSVar:DBHit:DB$ LoseLife | Defined$ Player.Opponent | LifeAmount$ 3 | SubAbility$ "
             "DBHit2\nSVar:DBHit2:DB$ LoseLife | Defined$ Player.Opponent | LifeAmount$ 2\nSVar:DBGain:DB$ GainLife | "
             "Defined$ You | LifeAmount$ 4\nSVar:DBTail:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    {"fork2", "Name:Test Fork Two\nManaCost:B\nTypes:Sorcery\nA:SP$ Branch | BranchConditionSVar$ Crits | "
              "BranchConditionSVarCompare$ GE2 | TrueSubAbility$ DBHit\nSVar:Crits:Count$Valid "
              "Creature.YouCtrl\nSVar:DBHit:DB$ LoseLife | Defined$ Player.Opponent | LifeAmount$ 5\n"},
    {"late",
     "Name:Test Late\nManaCost:B\nTypes:Sorcery\nA:SP$ GainLife | Defined$ You | LifeAmount$ 1 | SubAbility$ "
     "DBFork\nSVar:DBFork:DB$ Branch | BranchConditionSVar$ Crits | TrueSubAbility$ DBHit\nSVar:Crits:Count$Valid "
     "Creature.YouCtrl\nSVar:DBHit:DB$ LoseLife | Defined$ Player.Opponent | LifeAmount$ 5\n"},
    {"wiped",
     "Name:Test Wiped\nManaCost:B\nTypes:Sorcery\nA:SP$ DestroyAll | ValidCards$ Creature | SubAbility$ "
     "DBFork\nSVar:DBFork:DB$ Branch | BranchConditionSVar$ Crits | TrueSubAbility$ DBHit\nSVar:Crits:Count$Valid "
     "Creature.YouCtrl\nSVar:DBHit:DB$ LoseLife | Defined$ Player.Opponent | LifeAmount$ 5\n"},
    {"nested",
     "Name:Test Nested\nManaCost:B\nTypes:Sorcery\nA:SP$ Branch | BranchConditionSVar$ Crits | TrueSubAbility$ "
     "DBIn\nSVar:Crits:Count$Valid Creature.YouCtrl\nSVar:DBIn:DB$ Branch | BranchConditionSVar$ Crits | "
     "TrueSubAbility$ DBHit\nSVar:DBHit:DB$ LoseLife | Defined$ Player.Opponent | LifeAmount$ 5\n"},
    {"aim",
     "Name:Test Aim\nManaCost:B\nTypes:Instant\nA:SP$ TargetOnly | ValidTgts$ Creature | SubAbility$ "
     "DBFork\nSVar:DBFork:DB$ Branch | BranchConditionSVar$ X | BranchConditionSVarCompare$ EQ1 | TrueSubAbility$ "
     "DBHit | FalseSubAbility$ DBGain\nSVar:X:Targeted$Valid Creature.Legendary\nSVar:DBHit:DB$ LoseLife | Defined$ "
     "Player.Opponent | LifeAmount$ 3\nSVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 4\n"},
    // t8-1006: each arm link has its own gate (Y: a land you control) besides the Branch's (Crits: a creature).
    {"armgate", "Name:Test Armgate\nManaCost:B\nTypes:Sorcery\nA:SP$ Branch | BranchConditionSVar$ Crits | "
                "TrueSubAbility$ DBTrue | FalseSubAbility$ DBFalse\nSVar:Crits:Count$Valid Creature.YouCtrl\n"
                "SVar:Y:Count$Valid Land.YouCtrl\nSVar:DBTrue:DB$ GainLife | Defined$ You | LifeAmount$ 5 | "
                "ConditionCheckSVar$ Y | ConditionSVarCompare$ GE1\nSVar:DBFalse:DB$ GainLife | Defined$ You | "
                "LifeAmount$ 7 | ConditionCheckSVar$ Y | ConditionSVarCompare$ GE1\n"},
    {"legend", "Name:Test Legend\nManaCost:1 G\nTypes:Legendary Creature Bear\nPT:2/2\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    // A hand pick after a zone move: the discard can only be asked once the bounce has happened, so the resolve pauses.
    {"pause", "Name:Test Pause\nManaCost:B\nTypes:Sorcery\nA:SP$ ChangeZone | ValidTgts$ Creature | Origin$ "
              "Battlefield | Destination$ Hand | SubAbility$ DBDiscard\nSVar:DBDiscard:DB$ Discard | Defined$ You | "
              "NumCards$ 1 | Mode$ TgtChoose\n"},
    // Harvest Wurm's shape: the sacrifice's gate reads what the move remembered, and a bare Sacrifice takes the source.
    {"wurm", "Name:Test Wurm\nManaCost:B\nTypes:Artifact Creature Wurm\nPT:1/1\nA:AB$ Discard | Cost$ 0 | Defined$ You "
             "| NumCards$ 1 | Mode$ Hand | RememberDiscarded$ True | SubAbility$ DBSac\nSVar:DBSac:DB$ Sacrifice | "
             "ConditionCheckSVar$ X | ConditionSVarCompare$ LT1\nSVar:X:Remembered$Amount\n"},
    // Strixhaven Stadium's shape: a Branch after a counter, counting the counters the earlier link put on.
    {"stadium", "Name:Test Stadium\nManaCost:B\nTypes:Sorcery\nA:SP$ PutCounter | ValidTgts$ Creature.YouCtrl | "
                "CounterType$ CHARGE | CounterNum$ 1 | SubAbility$ DBBranch\nSVar:DBBranch:DB$ Branch | "
                "BranchConditionSVar$ X | BranchConditionSVarCompare$ GE1 | TrueSubAbility$ DBHit | "
                "FalseSubAbility$ DBGain\nSVar:X:Count$Valid Creature.YouCtrl+counters_GE1_CHARGE\n"
                "SVar:DBHit:DB$ LoseLife | Defined$ Player.Opponent | LifeAmount$ 3\n"
                "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 4\n"},
    // t8-1007b: a Branch after a counter whose arm (a TapAll with a gate of its own) canGuardArm refuses but asks
    // nobody, so expandLink leaves guardedBranch false and branchPausable decides: the plan pauses after the
    // PutCounter. Test Pauser Skip adds a missing SubAbility after the Branch, which turns pausing off, so the pause is
    // needed but not allowed.
    {"pauser", "Name:Test Pauser\nManaCost:B\nTypes:Sorcery\nA:SP$ PutCounter | ValidTgts$ Creature.YouCtrl | "
               "CounterType$ CHARGE | CounterNum$ 1 | SubAbility$ DBBranch\nSVar:DBBranch:DB$ Branch | "
               "BranchConditionSVar$ X | BranchConditionSVarCompare$ GE1 | TrueSubAbility$ DBTap\n"
               "SVar:X:Count$Valid Creature.YouCtrl+counters_GE2_CHARGE\nSVar:Y:Count$Valid Creature.YouCtrl\n"
               "SVar:DBTap:DB$ TapAll | ValidCards$ Creature.YouCtrl | ConditionCheckSVar$ Y | "
               "ConditionSVarCompare$ GE1\n"},
    {"pauserskip", "Name:Test Pauser Skip\nManaCost:B\nTypes:Sorcery\nA:SP$ PutCounter | ValidTgts$ Creature.YouCtrl | "
                   "CounterType$ CHARGE | CounterNum$ 1 | SubAbility$ DBBranch\nSVar:DBBranch:DB$ Branch | "
                   "BranchConditionSVar$ X | BranchConditionSVarCompare$ GE1 | TrueSubAbility$ DBTap | "
                   "SubAbility$ DBMissing\nSVar:X:Count$Valid Creature.YouCtrl+counters_GE2_CHARGE\n"
                   "SVar:Y:Count$Valid Creature.YouCtrl\nSVar:DBTap:DB$ TapAll | ValidCards$ Creature.YouCtrl | "
                   "ConditionCheckSVar$ Y | ConditionSVarCompare$ GE1\n"},
    // A Branch after a Dig: the condition counts what the Dig remembered.
    {"digbranch", "Name:Test Dig Branch\nManaCost:B\nTypes:Sorcery\nA:SP$ Dig | DigNum$ 1 | ChangeNum$ All | "
                  "DestinationZone$ Hand | RememberChanged$ True | SubAbility$ DBBranch\nSVar:DBBranch:DB$ Branch | "
                  "BranchConditionSVar$ X | TrueSubAbility$ DBHit | FalseSubAbility$ DBGain\n"
                  "SVar:X:Remembered$Valid Card\nSVar:DBHit:DB$ LoseLife | Defined$ Player.Opponent | "
                  "LifeAmount$ 3\nSVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 4\n"},
    // T8-384: both arms of a Branch on remembered cards end in a Cleanup.
    {"digcleanup", "Name:Test Dig Cleanup\nManaCost:B\nTypes:Sorcery\nA:SP$ Dig | DigNum$ 1 | ChangeNum$ All | "
                   "DestinationZone$ Hand | RememberChanged$ True | SubAbility$ DBBranch\nSVar:DBBranch:DB$ Branch | "
                   "BranchConditionSVar$ X | TrueSubAbility$ DBHit | FalseSubAbility$ DBGain\n"
                   "SVar:X:Remembered$Valid Card\nSVar:DBHit:DB$ LoseLife | Defined$ Player.Opponent | LifeAmount$ 3 | "
                   "SubAbility$ DBCleanup\nSVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 4 | SubAbility$ "
                   "DBCleanup\nSVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    // T8-384: the Cleanup follows the Branch itself (Lorehold Excavation's shape) instead of ending each arm.
    {"cleanuptail", "Name:Test Cleanup Tail\nManaCost:B\nTypes:Sorcery\nA:SP$ Dig | DigNum$ 1 | ChangeNum$ All | "
                    "DestinationZone$ Hand | RememberChanged$ True | SubAbility$ DBBranch\nSVar:DBBranch:DB$ Branch | "
                    "BranchConditionSVar$ X | TrueSubAbility$ DBHit | FalseSubAbility$ DBGain | SubAbility$ "
                    "DBCleanup\nSVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\nSVar:X:Remembered$Valid Card\n"
                    "SVar:DBHit:DB$ LoseLife | Defined$ Player.Opponent | LifeAmount$ 3\n"
                    "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 4\n"},
    // T8-384: an arm's amount reads the remembered cards although the Cleanup after the Branch has cleared them.
    {"cleanupamount",
     "Name:Test Cleanup Amount\nManaCost:B\nTypes:Sorcery\nA:SP$ Dig | DigNum$ 1 | ChangeNum$ All | "
     "DestinationZone$ Hand | RememberChanged$ True | SubAbility$ DBBranch\nSVar:DBBranch:DB$ Branch | "
     "BranchConditionSVar$ X | TrueSubAbility$ DBHit | FalseSubAbility$ DBGain | SubAbility$ "
     "DBCleanup\nSVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\nSVar:X:Remembered$Valid Card\n"
     "SVar:DBHit:DB$ LoseLife | Defined$ Player.Opponent | LifeAmount$ Y\n"
     "SVar:Y:Remembered$Valid Card\nSVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 4\n"},
    // T8-384: nothing remembered matches, so the false arm (a registered family) runs.
    {"falsearm", "Name:Test False Arm\nManaCost:B\nTypes:Sorcery\nA:SP$ Dig | DigNum$ 1 | ChangeNum$ All | "
                 "DestinationZone$ Hand | RememberChanged$ True | SubAbility$ DBBranch\nSVar:DBBranch:DB$ Branch | "
                 "BranchConditionSVar$ X | TrueSubAbility$ DBGain | FalseSubAbility$ DBTap\n"
                 "SVar:X:Remembered$Valid Planeswalker\nSVar:DBTap:DB$ TapAll | ValidCards$ Creature\n"
                 "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 4\n"},
    // T8-384: an arm that asks (a Scry) would prompt for a step the gate may skip, so the Branch stays manual.
    {"scryarm", "Name:Test Scry Arm\nManaCost:B\nTypes:Sorcery\nA:SP$ Dig | DigNum$ 1 | ChangeNum$ All | "
                "DestinationZone$ Hand | RememberChanged$ True | SubAbility$ DBBranch\nSVar:DBBranch:DB$ Branch | "
                "BranchConditionSVar$ X | TrueSubAbility$ DBScry | FalseSubAbility$ DBGain\n"
                "SVar:X:Remembered$Valid Card\nSVar:DBScry:DB$ Scry | ScryNum$ 1\n"
                "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 4\n"},
    // A Branch after a bounce: the condition counts the creatures you control, which the bounce changes.
    {"bouncebranch", "Name:Test Bounce Branch\nManaCost:B\nTypes:Sorcery\nA:SP$ ChangeZone | ValidTgts$ Creature | "
                     "Origin$ Battlefield | Destination$ Hand | SubAbility$ DBBranch\nSVar:DBBranch:DB$ Branch | "
                     "BranchConditionSVar$ X | TrueSubAbility$ DBHit | FalseSubAbility$ DBGain\n"
                     "SVar:X:Count$Valid Creature.YouCtrl\nSVar:DBHit:DB$ LoseLife | Defined$ Player.Opponent | "
                     "LifeAmount$ 3\nSVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 4\n"},
    // A link gated on whose turn it is: the gate holds only on the controller's turn.
    {"turngate", "Name:Test Turn Gate\nManaCost:B\nTypes:Sorcery\nA:SP$ GainLife | Defined$ You | LifeAmount$ 1 | "
                 "SubAbility$ DBGate\nSVar:DBGate:DB$ GainLife | Defined$ You | LifeAmount$ 2 | "
                 "ConditionPlayerTurn$ True | SubAbility$ DBTail\nSVar:DBTail:DB$ GainLife | Defined$ You | "
                 "LifeAmount$ 4\n"},
    // A link gated on a count: the gate is measured when the link is planned.
    {"sgate", "Name:Test Svar Gate\nManaCost:B\nTypes:Sorcery\nA:SP$ GainLife | Defined$ You | LifeAmount$ 1 | "
              "SubAbility$ DBGate\nSVar:DBGate:DB$ GainLife | Defined$ You | LifeAmount$ 2 | ConditionCheckSVar$ X | "
              "ConditionSVarCompare$ GE1 | SubAbility$ DBTail\nSVar:X:Count$Valid Creature.YouCtrl\n"
              "SVar:DBTail:DB$ GainLife | Defined$ You | LifeAmount$ 4\n"},
};

Event_PromptRequest requestOf(const GameEventStorage &ges)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_PromptRequest::ext) &&
            !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
            return event.GetExtension(Event_PromptRequest::ext);
        }
    }
    return {};
}

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Fork",       "Test Fork Two",    "Test Fork Two",      "Test Late",
                             "Test Nested",     "Test Aim",         "Test Aim",           "Test Legend",
                             "Test Wiped",      "Test Pause",       "Test Wurm",          "Test Stadium",
                             "Test Dig Branch", "Test Dig Cleanup", "Test Cleanup Tail",  "Test Cleanup Amount",
                             "Test False Arm",  "Test Scry Arm",    "Test Bounce Branch", "Test Turn Gate",
                             "Test Svar Gate",  "Test Armgate",     "Test Pauser",        "Test Pauser Skip"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Bear", "main");
    }
    // These run twice in one test, each cast needing its own card.
    deck.addCard("Test Turn Gate", "main");
    deck.addCard("Test Svar Gate", "main");
    for (int i = 0; i < 3; ++i) {
        deck.addCard("Test Armgate", "main");
    }
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class BranchTest : public ::testing::Test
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

    void startGame(bool commander = false, bool automate = true)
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
                          .commanderRules = commander,
                          .automateCardEffects = automate};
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

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to @p to and returns it.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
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

    static void move(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        CardToMove cardToMove;
        cardToMove.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, zone(player, from), {&cardToMove}, zone(player, to), 0, 0), Response::RespOk);
    }

    static Server_Counter *counter(Server_Player *player, const QString &name)
    {
        for (Server_Counter *c : player->getCounters()) {
            if (c->getName() == name) {
                return c;
            }
        }
        return nullptr;
    }

    static int pool(Server_Player *player, const QString &name)
    {
        const Server_Counter *c = counter(player, name);
        return c ? c->getCount() : -1;
    }

    static void setPool(Server_Player *player, const QString &name, int value)
    {
        Server_Counter *c = counter(player, name);
        ASSERT_NE(c, nullptr);
        ASSERT_TRUE(c->setCount(value) || c->getCount() == value);
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode activate(Server_Player *player, Server_Card *source, GameEventStorage &ges)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(source->getId());
        cmd.set_zone(source->getZone() ? source->getZone()->getName().toStdString() : "table");
        cmd.set_ability_index(0);
        cmd.set_pay_cost(true);
        ResponseContainer rc(0);
        return player->cmdActivateAbility(cmd, rc, ges);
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

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static Response::ResponseCode
    answer(Server_Player *player, unsigned promptId, std::initializer_list<unsigned> options, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (unsigned o : options) {
            cmd.add_option(o);
        }
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    /// Answers the open question with the option for card @p cardId.
    Response::ResponseCode answerPending(Server_Player *player, int cardId, GameEventStorage &ges)
    {
        const PendingResolve *pending = game->getPendingResolve();
        if (!pending) {
            ADD_FAILURE() << "no question is open";
            return Response::RespContextError;
        }
        Command_PromptResponse cmd;
        cmd.set_prompt_id(pending->promptId);
        for (int i = 0; i < pending->spec.options.size(); ++i) {
            if (pending->spec.options[i].cardId == cardId) {
                cmd.add_option(i);
                ResponseContainer rc(0);
                return player->cmdPromptResponse(cmd, rc, ges);
            }
        }
        ADD_FAILURE() << "card " << cardId << " is not an option";
        return Response::RespContextError;
    }

    static int handSize(Server_Player *player)
    {
        return zone(player, ZoneNames::HAND)->getCards().size();
    }

    /// The gap records written so far, as `code: detail`, for a failing expectation.
    QStringList gaps() const
    {
        QStringList out;
        for (const gaplog::GapRecord &gap : game->gapRecorder().snapshot().gaps) {
            out << gap.code + QStringLiteral(": ") + gap.detail;
        }
        return out;
    }

    /// The reason of a RESOLVE_REFUSED notice in @p ges, empty when the resolve was not refused.
    static QString refusalOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                const Event_GameLogNotice &notice = event.GetExtension(Event_GameLogNotice::ext);
                if (notice.notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                    return QString::fromStdString(notice.reason());
                }
            }
        }
        return {};
    }
};

#define CAST(spell, name, p)                                                                                           \
    Server_Card *spell = put(p, name, ZoneNames::STACK);                                                               \
    ASSERT_NE(spell, nullptr)

TEST_F(BranchTest, TrueSideRunsWithItsWholeChainThenTheTail)
{
    startGame();
    put(players[0], "Test Bear");
    CAST(spell, "Test Fork", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40 - 3 - 2);
    EXPECT_EQ(players[0]->getLifeTotal(), 40 + 1) << "the false side did not run; the tail did";
}

TEST_F(BranchTest, FalseSideRunsWhenTheCountFails)
{
    startGame();
    CAST(spell, "Test Fork", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    EXPECT_EQ(players[0]->getLifeTotal(), 40 + 4 + 1);
}

TEST_F(BranchTest, ArmLinkOwnGateAndBranchGateBothHold)
{
    startGame();
    put(players[0], "Test Bear");
    put(players[0], "Forest");
    CAST(spell, "Test Armgate", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(players[0]->getLifeTotal(), 40 + 5) << "branch true and the arm's own gate true: the true arm ran";
}

TEST_F(BranchTest, ArmLinkOwnGateFalseSkipsTheLink)
{
    startGame();
    put(players[0], "Test Bear");
    CAST(spell, "Test Armgate", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(players[0]->getLifeTotal(), 40) << "branch true but the arm's own gate false";
}

TEST_F(BranchTest, ArmLinkOwnGateIsNotEnoughWhenTheBranchFails)
{
    startGame();
    put(players[0], "Forest");
    CAST(spell, "Test Armgate", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    // The true arm's own gate holds, but the Branch says false; the false arm's own gate holds too.
    EXPECT_EQ(players[0]->getLifeTotal(), 40 + 7);
}

TEST_F(BranchTest, FalseArmOwnGateFalseSkipsToo)
{
    startGame();
    CAST(spell, "Test Armgate", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
}

TEST_F(BranchTest, CompareAndMissingFalseSide)
{
    startGame();
    put(players[0], "Test Bear");
    CAST(one, "Test Fork Two", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], one, ges), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40) << "one creature is below GE2";
    put(players[0], "Test Bear");
    CAST(two, "Test Fork Two", players[0]);
    GameEventStorage more;
    ASSERT_EQ(resolve(players[0], two, more), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 35);
}

TEST_F(BranchTest, ConditionReadsTheTargetOfAnEarlierLink)
{
    startGame();
    Server_Card *legend = put(players[1], "Test Legend");
    Server_Card *bear = put(players[1], "Test Bear");
    CAST(hit, "Test Aim", players[0]);
    ASSERT_EQ(arrow(players[0], hit, legend), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], hit, ges), Response::RespOk) << "a Targeted$Valid condition is automated";
    EXPECT_EQ(players[1]->getLifeTotal(), 40 - 3) << "the legendary target takes the true side";
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    CAST(gain, "Test Aim", players[0]);
    ASSERT_EQ(arrow(players[0], gain, bear), Response::RespOk);
    GameEventStorage more;
    ASSERT_EQ(resolve(players[0], gain, more), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40 - 3) << "the false side does not hit";
    EXPECT_EQ(players[0]->getLifeTotal(), 40 + 4);
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40) << "undo returns the false side's life";
}

TEST_F(BranchTest, UndoRestores)
{
    startGame();
    put(players[0], "Test Bear");
    CAST(spell, "Test Fork", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
}

TEST_F(BranchTest, ConditionAfterAnEffectThatCannotChangeItRuns)
{
    startGame();
    put(players[0], "Test Bear");
    CAST(spell, "Test Late", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40 + 1);
    EXPECT_EQ(players[1]->getLifeTotal(), 40 - 5) << "gaining life does not change the creature count";
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
}

TEST_F(BranchTest, NestingStaysManual)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    CAST(spell, "Test Nested", players[0]);
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    EXPECT_EQ(bear->getZone()->getName(), ZoneNames::TABLE);
}

// F1-5: a Branch behind an earlier effect now reads its count when it is reached (CR 608.2c). The wipe kills the only
// creature first, so the count is 0, the condition fails and the hit does not happen. It used to stay manual.
TEST_F(BranchTest, ConditionAnEarlierEffectChangesIsMeasuredAfterIt)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    CAST(spell, "Test Wiped", players[0]);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    EXPECT_EQ(bear->getZone()->getName(), ZoneNames::GRAVE);
}

// A hand pick after a zone move pauses: the discard is asked once the bounce has happened, and the whole resolve is
// one undo unit.
TEST_F(BranchTest, DiscardAfterAZoneMovePausesAndResolves)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    put(players[0], "Forest", ZoneNames::HAND);
    put(players[0], "Forest", ZoneNames::HAND);
    CAST(spell, "Test Pause", players[0]);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    const int hand = handSize(players[0]);
    ASSERT_GT(hand, 0);
    Server_Card *toDiscard = zone(players[0], ZoneNames::HAND)->getCards().first();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the discard is asked after the bounce";
    GameEventStorage done;
    ASSERT_EQ(answerPending(players[0], toDiscard->getId(), done), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), hand - 1);
    EXPECT_EQ(bear->getZone()->getName(), ZoneNames::HAND);
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(bear->getZone()->getName(), ZoneNames::TABLE) << "undo takes the bounce back too";
}

// A Branch after a counter reads the counters when the branch is reached.
TEST_F(BranchTest, BranchAfterACounterCountsTheNewCounters)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    CAST(spell, "Test Stadium", players[0]);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(players[1]->getLifeTotal(), 40 - 3) << "the counter is there when the condition is read";
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
}

// T8-384: a Branch that counts what a Dig remembered is measured when its first arm is reached, from the cards the
// plan handed the guard (design-f1-step-conditions.md): the dug card was remembered, so the true arm runs.
TEST_F(BranchTest, BranchAfterADigReadsTheRememberedCards)
{
    startGame();
    CAST(spell, "Test Dig Branch", players[0]);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(players[1]->getLifeTotal(), 40 - 3);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
}

// T8-384: the Cleanup that ends one arm is not run for the other, so the true arm reads the remembered card.
TEST_F(BranchTest, BranchArmsEndingInACleanupStillReadTheRememberedCards)
{
    startGame();
    CAST(spell, "Test Dig Cleanup", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(players[1]->getLifeTotal(), 40 - 3);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
}

// T8-384: a Cleanup that follows the Branch (not each arm) clears the cards after the gate has been measured.
TEST_F(BranchTest, CleanupAfterTheBranchStillLetsTheGateReadTheRememberedCards)
{
    startGame();
    CAST(spell, "Test Cleanup Tail", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(players[1]->getLifeTotal(), 40 - 3);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
}

// T8-384: an arm's amount that reads the remembered cards is measured from the planned set, not the cleared one.
TEST_F(BranchTest, ArmAmountReadsTheRememberedCardsAfterACleanup)
{
    startGame();
    CAST(spell, "Test Cleanup Amount", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(players[1]->getLifeTotal(), 40 - 1) << "one card was remembered";
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
}

// T8-384: the gate fails, so only the false arm's handler effect runs, and undo takes it back.
TEST_F(BranchTest, FalseHandlerArmRunsAndUndoes)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    CAST(spell, "Test False Arm", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(bear->getTapped());
    EXPECT_EQ(players[0]->getLifeTotal(), 40) << "the true arm is skipped";
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_FALSE(bear->getTapped());
}

// T8-384: an arm that asks the player something is not planned ahead of its gate.
TEST_F(BranchTest, ArmThatAsksStaysManual)
{
    startGame();
    CAST(spell, "Test Scry Arm", players[0]);
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
}

// A Branch after a bounce counts the board the bounce left.
TEST_F(BranchTest, BranchAfterABounceReadsTheNewBoard)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    CAST(spell, "Test Bounce Branch", players[0]);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40 + 4) << "the bounced creature is gone when the condition is read";
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
}

// A bare Sacrifice (no SacValid$) takes the source, and its gate is read after the move that remembered a card.
TEST_F(BranchTest, BareSacrificeGateAfterAZoneMove)
{
    startGame();
    game->setActivePlayer(players[0]->getPlayerId());
    game->setActivePhase(3);
    Server_Card *wurm = put(players[0], "Test Wurm");
    ASSERT_NE(wurm, nullptr);
    Server_Card *forest = put(players[0], "Forest", ZoneNames::HAND);
    ASSERT_NE(forest, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(activate(players[0], wurm, ges), Response::RespOk) << gaps().join(QStringLiteral("; ")).toStdString();
    Server_Card *token = zone(players[0], ZoneNames::STACK)->getCards().last();
    GameEventStorage done;
    ASSERT_EQ(resolve(players[0], token, done), Response::RespOk) << gaps().join(QStringLiteral("; ")).toStdString();
    EXPECT_EQ(forest->getZone()->getName(), ZoneNames::GRAVE) << "the hand card was discarded";
    EXPECT_EQ(wurm->getZone()->getName(), ZoneNames::TABLE) << "one remembered card: no sacrifice";
}

TEST_F(BranchTest, BareSacrificeHappensWhenNothingWasRemembered)
{
    startGame();
    game->setActivePlayer(players[0]->getPlayerId());
    game->setActivePhase(3);
    Server_Card *wurm = put(players[0], "Test Wurm");
    ASSERT_NE(wurm, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(activate(players[0], wurm, ges), Response::RespOk) << gaps().join(QStringLiteral("; ")).toStdString();
    Server_Card *token = zone(players[0], ZoneNames::STACK)->getCards().last();
    GameEventStorage done;
    ASSERT_EQ(resolve(players[0], token, done), Response::RespOk) << gaps().join(QStringLiteral("; ")).toStdString();
    EXPECT_EQ(wurm->getZone()->getName(), ZoneNames::GRAVE) << "nothing remembered: the source is sacrificed";
}

// ConditionPlayerTurn$ on a link: it runs on its controller's turn and is skipped on another player's.
TEST_F(BranchTest, PlayerTurnGateRunsOnlyOnTheControllersTurn)
{
    startGame();
    game->setActivePlayer(players[0]->getPlayerId());
    CAST(own, "Test Turn Gate", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], own, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(players[0]->getLifeTotal(), 40 + 1 + 2 + 4);
    game->setActivePlayer(players[1]->getPlayerId());
    CAST(other, "Test Turn Gate", players[0]);
    GameEventStorage more;
    ASSERT_EQ(resolve(players[0], other, more), Response::RespOk) << refusalOf(more).toStdString();
    EXPECT_EQ(players[0]->getLifeTotal(), 40 + 1 + 2 + 4 + 1 + 4) << "the gated link is skipped, the tail still runs";
}

// ConditionCheckSVar$ on a link: it runs when the count passes the compare.
TEST_F(BranchTest, ConditionCheckSVarGateRunsWhenTheCountPasses)
{
    startGame();
    CAST(without, "Test Svar Gate", players[0]);
    GameEventStorage none;
    ASSERT_EQ(resolve(players[0], without, none), Response::RespOk) << refusalOf(none).toStdString();
    EXPECT_EQ(players[0]->getLifeTotal(), 40 + 1 + 4) << "no creature: the gated link is skipped";
    put(players[0], "Test Bear");
    CAST(with, "Test Svar Gate", players[0]);
    GameEventStorage one;
    ASSERT_EQ(resolve(players[0], with, one), Response::RespOk) << refusalOf(one).toStdString();
    EXPECT_EQ(players[0]->getLifeTotal(), 40 + 1 + 4 + 1 + 2 + 4) << "one creature: the gated link runs";
}

} // namespace

// t8-1007b: Strixhaven Stadium itself stays manual (its LosesGame arm asks a concede question while planning), so
// these tests use made-up arms that ask nothing. The Branch after a counter is planned after a pause: the resumed
// segment reads the count on the live board, so it includes the counter the first link put on (CR 608.2c).
namespace
{
QStringList reasonsOfScript(const QString &text)
{
    const rules::FaceSupport support = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
    QStringList all;
    for (const rules::AbilitySupport &ability : support.abilities) {
        all.append(ability.reasons);
    }
    return all;
}

const QString kPauserText = QStringLiteral(
    "Name:Test Pauser\nManaCost:B\nTypes:Sorcery\nA:SP$ PutCounter | ValidTgts$ Creature.YouCtrl | "
    "CounterType$ CHARGE | CounterNum$ 1 | SubAbility$ DBBranch\nSVar:DBBranch:DB$ Branch | BranchConditionSVar$ X | "
    "BranchConditionSVarCompare$ GE1 | TrueSubAbility$ DBTap\nSVar:X:Count$Valid Creature.YouCtrl+counters_GE2_CHARGE\n"
    "SVar:Y:Count$Valid Creature.YouCtrl\nSVar:DBTap:DB$ TapAll | ValidCards$ Creature.YouCtrl | "
    "ConditionCheckSVar$ Y | ConditionSVarCompare$ GE1\n");
} // namespace

TEST_F(BranchTest, PauseAfterCounterParserAcceptsAnArmThatAsksNothing)
{
    EXPECT_FALSE(reasonsOfScript(kPauserText).contains(QStringLiteral("branch:after-putcounter")))
        << reasonsOfScript(kPauserText).join(' ').toStdString();
}

TEST_F(BranchTest, PauseAfterCounterParserStillRefusesALosesGameOrOptionalArm)
{
    QString loses = kPauserText;
    loses.replace(QStringLiteral("DB$ TapAll | ValidCards$ Creature.YouCtrl"),
                  QStringLiteral("DB$ LosesGame | Defined$ Player.Opponent"));
    EXPECT_TRUE(reasonsOfScript(loses).contains(QStringLiteral("branch:after-putcounter")))
        << reasonsOfScript(loses).join(' ').toStdString();
    QString optional = kPauserText;
    optional.replace(QStringLiteral("DB$ TapAll | ValidCards$ Creature.YouCtrl"),
                     QStringLiteral("DB$ TapAll | ValidCards$ Creature.YouCtrl | Optional$ True"));
    EXPECT_TRUE(reasonsOfScript(optional).contains(QStringLiteral("branch:after-putcounter")))
        << reasonsOfScript(optional).join(' ').toStdString();
}

TEST_F(BranchTest, PauseAfterCounterTheCounterThatReachesTheCountRunsTheArm)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_TRUE(bear->setCounterByType(QStringLiteral("CHARGE"), 1));
    CAST(spell, "Test Pauser", players[0]);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(refusalOf(ges), QString()) << gaps().join('\n').toStdString();
    EXPECT_EQ(bear->getCounter(bear->counterIdForType(QStringLiteral("CHARGE"))), 2);
    EXPECT_TRUE(bear->getTapped()) << "the count includes the counter just put on";
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

TEST_F(BranchTest, PauseAfterCounterACounterBelowTheCountSkipsTheArm)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    CAST(spell, "Test Pauser", players[0]);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(bear->getCounter(bear->counterIdForType(QStringLiteral("CHARGE"))), 1);
    EXPECT_FALSE(bear->getTapped());
}

TEST_F(BranchTest, PauseAfterCounterUndoTakesBackTheCounterAndTheArm)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_TRUE(bear->setCounterByType(QStringLiteral("CHARGE"), 1));
    CAST(spell, "Test Pauser", players[0]);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_TRUE(bear->getTapped());
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(bear->getCounter(bear->counterIdForType(QStringLiteral("CHARGE"))), 1);
    EXPECT_FALSE(bear->getTapped());
}

// The pause is needed but the plan can't pause (a missing SubAbility turns pausing off): the arms are never planned
// with the count from before the PutCounter; the resolve is refused with the old branch:after- reason.
TEST_F(BranchTest, PauseAfterCounterRefusedWhenThePlanCannotPause)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_TRUE(bear->setCounterByType(QStringLiteral("CHARGE"), 1));
    CAST(spell, "Test Pauser Skip", players[0]);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_NE(refusalOf(ges).indexOf(QStringLiteral("branch:after-putcounter")), -1)
        << refusalOf(ges).toStdString() << " / " << gaps().join('\n').toStdString();
    EXPECT_FALSE(bear->getTapped());
    EXPECT_EQ(bear->getCounter(bear->counterIdForType(QStringLiteral("CHARGE"))), 1);
}
