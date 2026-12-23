/** @file train_t8_456_choices_and_for_each_loop_keys_test.cpp
 *  @brief Tests for the choices and for-each loop keys of T8-456: `RepeatOptionalForEachPlayer$`, `ChooseOrder$
 *         True` on a loop over an earlier link's targets, and `ControlledBy Player.IsRemembered` in a loop pass.
 *         Scripts are made-up cards in Forge syntax.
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
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// The global `RNG_Abstract *rng` is provided by movecard_rng.cpp only for grouped suites; this standalone test
// defines it itself, as every ungrouped movecard test does.
RNG_Abstract *rng = nullptr;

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

// RepeatOptionalForEachPlayer: each opponent may run their pass; the tail always runs.
const char *kTemptScript =
    "Name:Test Tempt\nManaCost:B\nTypes:Sorcery\nA:SP$ RepeatEach | RepeatPlayers$ Player.Opponent | "
    "RepeatSubAbility$ DBGain | RepeatOptionalForEachPlayer$ True | RepeatOptionalMessage$ Gain 2 life? | "
    "SubAbility$ DBTail\nSVar:DBGain:DB$ GainLife | Defined$ Player.IsRemembered | LifeAmount$ 2\n"
    "SVar:DBTail:DB$ GainLife | Defined$ You | LifeAmount$ 1\n";
// ChooseOrder over the targets of an earlier link.
const char *kOrderScript =
    "Name:Test Ordered Targets\nManaCost:B\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Battlefield | "
    "Destination$ Hand | ValidTgts$ Creature | TargetMin$ 2 | TargetMax$ 2 | SubAbility$ DBEach\n"
    "SVar:DBEach:DB$ RepeatEach | DefinedCards$ Targeted | ChooseOrder$ True | RepeatSubAbility$ DBHurt\n"
    "SVar:DBHurt:DB$ LoseLife | Defined$ RememberedController | LifeAmount$ 2\n";
// A player loop whose pass sacrifices that player's creatures, except the ones this resolve remembered.
const char *kSacScript =
    "Name:Test Vow\nManaCost:B\nTypes:Sorcery\nA:SP$ ChooseCard | Choices$ Creature.YouCtrl | RememberChosen$ True | "
    "SubAbility$ DBEach\nSVar:DBEach:DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBSac\n"
    "SVar:DBSac:DB$ SacrificeAll | ValidCards$ Creature.!IsRemembered+ControlledBy Player.IsRemembered\n";

const char *kScripts[][2] = {
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"tempt", kTemptScript},
    {"orderedTargets", kOrderScript},
    {"vow", kSacScript},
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
    for (const char *name : {"Test Tempt", "Test Ordered Targets", "Test Vow"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8ChoicesLoopTest : public ::testing::Test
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

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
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

    /// Answers the one pending question with option @p option, as the player it is addressed to.
    void answerPending(int option)
    {
        const PendingResolve *pending = game->getPendingResolve();
        ASSERT_NE(pending, nullptr);
        Server_Player *responder = nullptr;
        for (Server_Player *p : players) {
            if (p->getPlayerId() == pending->responderId) {
                responder = p;
            }
        }
        ASSERT_NE(responder, nullptr);
        Command_PromptResponse response;
        response.set_prompt_id(pending->promptId);
        response.add_option(option);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(responder->cmdPromptResponse(response, rc, ges), Response::RespOk);
        ges.sendToGame(game);
    }
};

TEST_F(T8ChoicesLoopTest, OptionalPassIsAskedToThatPlayerAndRunsWhenAccepted)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Tempt", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    EXPECT_EQ(pending->responderId, players[1]->getPlayerId()) << "the pass player answers, not the caster";
    EXPECT_EQ(pending->spec.kind, PromptSpec::Confirm);
    answerPending(0); // yes
    EXPECT_EQ(players[1]->getLifeTotal(), 42) << "the accepted pass runs its chain";
    EXPECT_EQ(players[0]->getLifeTotal(), 41) << "the tail after the loop runs";
}

TEST_F(T8ChoicesLoopTest, OptionalPassDeclinedSkipsOnlyThatPass)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Tempt", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answerPending(1); // no
    EXPECT_EQ(players[1]->getLifeTotal(), 40) << "the declined pass does not run";
    EXPECT_EQ(players[0]->getLifeTotal(), 41) << "the tail after the loop still runs";
}

TEST_F(T8ChoicesLoopTest, TargetedLoopWithChooseOrderAsksTheCasterAndRunsEveryPass)
{
    startGame();
    Server_Card *a = put(players[0], "Test Bear");
    Server_Card *b = put(players[1], "Test Bear");
    Server_Card *spell = put(players[0], "Test Ordered Targets", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const auto aim = [&](Server_Player *owner, Server_Card *at) {
        Command_CreateArrow arrow;
        arrow.set_start_player_id(players[0]->getPlayerId());
        arrow.set_start_zone(ZoneNames::STACK);
        arrow.set_start_card_id(spell->getId());
        arrow.set_target_player_id(owner->getPlayerId());
        arrow.set_target_zone(ZoneNames::TABLE);
        arrow.set_target_card_id(at->getId());
        ResponseContainer rc(0);
        GameEventStorage arrowEvents;
        ASSERT_EQ(players[0]->cmdCreateArrow(arrow, rc, arrowEvents), Response::RespOk);
    };
    aim(players[0], a);
    aim(players[1], b);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest ask = requestOf(ges);
    ASSERT_EQ(ask.prompt().kind(), ServerInfo_Prompt::ORDER_CARDS);
    ASSERT_EQ(ask.prompt().options_size(), 2) << "one option per target";
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], ask.prompt().prompt_id(), {1, 0}, done), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 38) << "one pass per target, in the answered order";
    EXPECT_EQ(players[1]->getLifeTotal(), 38);
}

TEST_F(T8ChoicesLoopTest, PassRemembersItsPlayerForControlledByIsRemembered)
{
    startGame();
    put(players[0], "Test Bear");
    put(players[0], "Test Bear");
    put(players[1], "Test Bear");
    put(players[1], "Test Bear");
    Server_Card *spell = put(players[0], "Test Vow", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    // The caster's ChooseCard pick is remembered; each pass sacrifices the rest of its player's creatures.
    const Event_PromptRequest ask = requestOf(ges);
    ASSERT_EQ(ask.prompt().kind(), ServerInfo_Prompt::PICK_CARDS);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], ask.prompt().prompt_id(), {0}, done), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 1) << "the remembered creature is kept";
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 0);
}

} // namespace
