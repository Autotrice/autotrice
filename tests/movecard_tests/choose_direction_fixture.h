/** @file choose_direction_fixture.h
 *  @brief Shared fixture for the ChooseDirection tests: made-up scripts, a quiet user interface and a seated game.
 *  @ingroup Tests
 */

#pragma once

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_combat_restrictions.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/choose_spec.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// The grouped movecard suite defines the global `RNG_Abstract *rng` (movecard_rng.cpp); this file only uses it.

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

constexpr int kUpkeepPhase = 1;           // phase index of the upkeep step
constexpr int kDeclareAttackersPhase = 5; // phase index of the declare attackers step (add_phase.h)
constexpr int kBarrierScript = 3;         // index of the "barrier" entry in kScripts

const char *kScripts[][2] = {
    {"direction", "Name:Test Direction\nManaCost:1 U\nTypes:Sorcery\n"
                  "A:SP$ ChooseDirection | SubAbility$ DBControl\n"
                  "SVar:DBControl:DB$ GainControlVariant | AllValid$ Permanent.nonLand+Other | "
                  "ChangeController$ NextPlayerInChosenDirection\n"},
    {"baredirection", "Name:Test Bare Direction\nManaCost:1 U\nTypes:Sorcery\n"
                      "A:SP$ ChooseDirection\n"},
    {"homecoming", "Name:Test Homecoming\nManaCost:1 U\nTypes:Sorcery\n"
                   "A:SP$ GainControlVariant | AllValid$ Creature | ChangeController$ CardOwner\n"},
    {"barrier", "Name:Test Barrier\nManaCost:4 W\nTypes:Enchantment\n"
                "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                "Execute$ TrigChooseDirection | TriggerDescription$ choose left or right.\n"
                "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | "
                "Execute$ TrigChooseDirection | Secondary$ True | TriggerDescription$ choose left or right.\n"
                "SVar:TrigChooseDirection:DB$ ChooseDirection\n"
                "S:Mode$ CantAttack | DefenderNotNearestToYouInChosenDirection$ True | Description$ x\n"
                "SVar:NonStackingEffect:True\n"},
    {"plain", "Name:Test Plain Choice\nManaCost:2\nTypes:Enchantment\n"
              "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
              "Execute$ T1 | TriggerDescription$ choose.\n"
              "SVar:T1:DB$ ChooseDirection\n"},
    {"bear", "Name:Test Bear\nManaCost:1 U\nTypes:Creature Bear\n"
             "PT:2/2\n"},
    {"blade", "Name:Test Blade\nManaCost:1 U\nTypes:Artifact Equipment\n"},
    {"field", "Name:Test Field\nManaCost:1 U\nTypes:Land\n"},
    // Pramikon, Sky Rampart: the same static, kept on its own as it enters, and no NonStackingEffect
    {"pramikon",
     "Name:Test Pramikon\nManaCost:3\nTypes:Legendary Creature Wall\nPT:1/5\n"
     "K:ETBReplacement:Other:ChooseDirection\n"
     "SVar:ChooseDirection:DB$ ChooseDirection | SpellDescription$ As CARDNAME enters, choose left or right.\n"
     "S:Mode$ CantAttack | DefenderNotNearestToYouInChosenDirection$ True | Description$ x\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 8; ++i) {
        for (const char *name : {"Test Direction", "Test Bare Direction", "Test Homecoming", "Test Barrier",
                                 "Test Plain Choice", "Test Bear", "Test Blade", "Test Field", "Test Pramikon"}) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class ChooseDirectionTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    static constexpr int kMaxSeats = 4;
    int seats = 3; ///< how many players startGame() seats (a test may raise it to 4 before starting)
    ServerInfo_User users[kMaxSeats];
    QuietUserInterface *uis[kMaxSeats] = {};
    Server_Game *game = nullptr;
    Server_Player *players[kMaxSeats] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        for (int i = 0; i < kMaxSeats; ++i) {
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
                          .maxPlayers = seats,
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
        for (int i = 0; i < seats; ++i) {
            game->addPlayer(uis[i], rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < seats; ++i) {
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

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Moves a @p name from the library to the battlefield through the move command, so its enters trigger is offered.
    static Server_Card *enterBattlefield(Server_Player *player, const QString &name)
    {
        Server_Card *inHand = put(player, name, ZoneNames::HAND);
        if (!inHand) {
            return nullptr;
        }
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(inHand->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        return player->getZones().value(ZoneNames::TABLE)->getCard(inHand->getId());
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static QString refusalOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }

    /// Whether @p card is on @p player's battlefield.
    static bool controls(Server_Player *player, Server_Card *card)
    {
        return player->getZones().value(ZoneNames::TABLE)->getCards().contains(card);
    }

    /// Resolves the direction spell for player 0 and picks @p option.
    void resolveDirection(int option)
    {
        Server_Card *spell = put(players[0], "Test Direction", ZoneNames::STACK);
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
        ASSERT_NE(game->getPendingResolve(), nullptr);
        EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::PickMode);
        GameEventStorage answer;
        ASSERT_EQ(choose(players[0], pendingId(), option, answer), Response::RespOk) << refusalOf(answer).toStdString();
    }

    unsigned pendingId() const
    {
        return game->getPendingResolve() ? game->getPendingResolve()->promptId : 0;
    }

    /// Answers the pending PICK_MODE prompt by its option index (0 = left, 1 = right).
    static Response::ResponseCode choose(Server_Player *player, unsigned promptId, int option, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        cmd.add_option(option);
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    /// Enters a Barrier under @p owner and answers its enters trigger with @p option (0 = left, 1 = right).
    Server_Card *enterBarrierChoosing(int owner, int option)
    {
        Server_Card *barrier = enterBattlefield(players[owner], "Test Barrier");
        EXPECT_NE(barrier, nullptr);
        if (!barrier || !resolveOfferOf(owner, barrier, option)) {
            return nullptr;
        }
        return barrier;
    }

    /// Resolves the trigger offer sourced by @p barrier on @p owner's stack and answers it with @p option.
    bool resolveOfferOf(int owner, Server_Card *barrier, int option)
    {
        Server_Card *offer = nullptr;
        for (Server_Card *card : players[owner]->getZones().value(ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger() && card->getOfferedTriggerSource() == barrier) {
                offer = card;
            }
        }
        EXPECT_NE(offer, nullptr);
        if (!offer) {
            return false;
        }
        GameEventStorage trig;
        EXPECT_EQ(resolve(players[owner], offer, trig), Response::RespOk) << refusalOf(trig).toStdString();
        GameEventStorage answered;
        EXPECT_EQ(choose(players[owner], pendingId(), option, answered), Response::RespOk);
        return true;
    }

    /// The combat restriction reports for player 0's @p attacker going at @p defender.
    int attackReports(Server_Card *attacker, int defender)
    {
        CombatAttack result;
        result.attackerPlayerId = 0;
        result.attackerCardId = attacker->getId();
        result.defenderPlayerId = defender;
        return combatRestrictionIssues(game, server.library, {result}, false).size();
    }
};

} // namespace
