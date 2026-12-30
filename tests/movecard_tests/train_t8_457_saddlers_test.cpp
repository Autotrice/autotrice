/** @file train_t8_457_saddlers_test.cpp
 *  @brief `Creature.SaddledThisTurn` in a CopyPermanent `Choices$` (Calamity, Galloping Inferno) names the creatures
 *         tapped to saddle the source Mount this turn, not the Mount's own saddled state. Made-up scripts.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_game_state_changed.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/attach_spec.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_self_state.h>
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

const char *kBear = "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n";
const char *kGiant = "Name:Test Giant\nManaCost:3 G\nTypes:Creature Giant\nPT:3/3\n";
const char *kMount = "Name:Test Mount\nManaCost:2 G\nTypes:Creature Horse Mount\nPT:3/3\nK:Saddle:2\n"
                     "A:AB$ CopyPermanent | Cost$ 0 | Choices$ Creature.nonLegendary+SaddledThisTurn\n";

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Mount", "Test Mount", "Test Giant", "Test Bear", "Test Bear"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class SaddleTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        server.library.addScript("mount", kMount);
        server.library.addScript("giant", kGiant);
        server.library.addScript("bear", kBear);
        server.library.addScript("forest", "Name:Forest\nTypes:Basic Land Forest\n");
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
        keepAllOpeningHands(game);
    }

    /// Moves the first card called @p name from the library to @p to and returns it.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *dest = player->getZones().value(to);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                const QList<Server_Card *> before = dest->getCards();
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, dest, 0, 0), Response::RespOk);
                for (Server_Card *moved : dest->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_ArrowTarget *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        if (const auto *card = dynamic_cast<Server_Card *>(target)) {
            cmd.set_target_player_id(card->getZone()->getPlayer()->getPlayerId());
            cmd.set_target_zone(card->getZone()->getName().toStdString());
            cmd.set_target_card_id(card->getId());
        } else {
            cmd.set_target_player_id(dynamic_cast<Server_Player *>(target)->getPlayerId());
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static Response::ResponseCode activate(Server_Player *player, Server_Card *card, int index, GameEventStorage &ges)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(index);
        ResponseContainer rc(0);
        return player->cmdActivateAbility(cmd, rc, ges);
    }

    static Server_Card *stackTop(Server_Player *player)
    {
        const QList<Server_Card *> cards = zone(player, ZoneNames::STACK)->getCards();
        return cards.isEmpty() ? nullptr : cards.last();
    }

    static QStringList activationReasons(const GameEventStorage &ges)
    {
        QStringList reasons;
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::ABILITY_ACTIVATED) {
                reasons << QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return reasons;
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

    static Event_PromptRequest requestOf(const GameEventStorage &ges)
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

    bool animated(const Server_Card *vehicle) const
    {
        return game->eotTypesOf(vehicle->getZone()->getPlayer()->getPlayerId(), vehicle->getId())
            .contains(QStringLiteral("Creature"));
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static Response::ResponseCode undoMana(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoMana cmd;
        ResponseContainer rc(0);
        return player->cmdUndoMana(cmd, rc, ges);
    }

    static Server_CardZone *zone(Server_Player *p, const char *name)
    {
        return p->getZones().value(name);
    }

    const rules::CardFace &face(const QString &name) const
    {
        const auto lookup = server.library.find(name);
        EXPECT_TRUE(lookup);
        return lookup.script->faces[lookup.face];
    }
};

/// Activates Saddle on @p mount (ability 0) and answers its cost with the first option; returns the ability on the
/// stack.
#define SADDLE_PAID(mount, token)                                                                                      \
    GameEventStorage act;                                                                                              \
    ASSERT_EQ(activate(players[0], mount, 1, act), Response::RespOk);                                                  \
    Server_Card *token = stackTop(players[0]);                                                                         \
    ASSERT_NE(token, nullptr);                                                                                         \
    const Event_PromptRequest prompt = requestOf(act);                                                                 \
    GameEventStorage paid;                                                                                             \
    ASSERT_EQ(answer(players[0], prompt.prompt().prompt_id(), {0}, paid), Response::RespOk)

namespace
{
int countNamed(Server_Player *p, const QString &name)
{
    int n = 0;
    for (const Server_Card *c : p->getZones().value(ZoneNames::TABLE)->getCards()) {
        n += c->getName() == name ? 1 : 0;
    }
    return n;
}
} // namespace

TEST_F(SaddleTest, CopyChoicesNameOnlyTheCreaturesThatSaddledTheSource)
{
    startGame();
    Server_Card *mount = put(players[0], "Test Mount", ZoneNames::TABLE);
    Server_Card *giant = put(players[0], "Test Giant", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_TRUE(mount && giant && bear);
    SADDLE_PAID(mount, token);
    GameEventStorage done;
    ASSERT_EQ(resolve(players[0], token, done), Response::RespOk);
    ASSERT_TRUE(mount->isSaddled(game->getTurnEpoch()));
    Server_Card *saddler = giant->getTapped() ? giant : bear;
    Server_Card *other = saddler == giant ? bear : giant;
    ASSERT_TRUE(saddler->getTapped());
    ASSERT_FALSE(other->getTapped());
    const int before = countNamed(players[0], saddler->getName());
    const int otherBefore = countNamed(players[0], other->getName());
    GameEventStorage copyAct;
    ASSERT_EQ(activate(players[0], mount, 0, copyAct), Response::RespOk);
    Server_Card *copyToken = stackTop(players[0]);
    ASSERT_NE(copyToken, nullptr);
    GameEventStorage copyDone;
    ASSERT_EQ(resolve(players[0], copyToken, copyDone), Response::RespOk);
    const Event_PromptRequest pick = requestOf(copyDone);
    ASSERT_EQ(pick.prompt().options_size(), 1) << "only the creature that saddled the Mount is offered";
    EXPECT_EQ(pick.prompt().options(0).card_id(), saddler->getId());
    GameEventStorage answered;
    ASSERT_EQ(answer(players[0], pick.prompt().prompt_id(), {0}, answered), Response::RespOk);
    EXPECT_EQ(countNamed(players[0], saddler->getName()), before + 1) << "the saddler is copied";
    EXPECT_EQ(countNamed(players[0], other->getName()), otherBefore) << "a creature that did not saddle is not";
    // Undo is symmetric: the copy goes away again.
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countNamed(players[0], saddler->getName()), before);
}

TEST_F(SaddleTest, AnUnsaddledMountDoesNotCopyAnotherSaddledMount)
{
    startGame();
    Server_Card *mountA = put(players[0], "Test Mount", ZoneNames::TABLE);
    Server_Card *mountB = put(players[0], "Test Mount", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_TRUE(mountA && mountB && bear);
    SADDLE_PAID(mountA, token);
    GameEventStorage done;
    ASSERT_EQ(resolve(players[0], token, done), Response::RespOk);
    ASSERT_TRUE(mountA->isSaddled(game->getTurnEpoch()));
    ASSERT_FALSE(mountB->isSaddled(game->getTurnEpoch()));
    const int before = countNamed(players[0], "Test Mount");
    GameEventStorage copyAct;
    ASSERT_EQ(activate(players[0], mountB, 0, copyAct), Response::RespOk);
    Server_Card *copyToken = stackTop(players[0]);
    ASSERT_NE(copyToken, nullptr);
    GameEventStorage copyDone;
    resolve(players[0], copyToken, copyDone);
    EXPECT_EQ(requestOf(copyDone).prompt().options_size(), 0) << "no creature saddled this Mount";
    EXPECT_EQ(countNamed(players[0], "Test Mount"), before) << "the other saddled Mount is not a candidate";
}

TEST_F(SaddleTest, NoSaddlerMeansNothingToCopy)
{
    startGame();
    Server_Card *mount = put(players[0], "Test Mount", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_TRUE(mount && bear);
    GameEventStorage copyAct;
    ASSERT_EQ(activate(players[0], mount, 0, copyAct), Response::RespOk);
    Server_Card *copyToken = stackTop(players[0]);
    ASSERT_NE(copyToken, nullptr);
    GameEventStorage copyDone;
    resolve(players[0], copyToken, copyDone);
    EXPECT_EQ(countNamed(players[0], "Test Bear"), 1);
}

TEST_F(SaddleTest, UndoingTheSaddleCostForgetsWhoSaddled)
{
    startGame();
    Server_Card *mount = put(players[0], "Test Mount", ZoneNames::TABLE);
    Server_Card *giant = put(players[0], "Test Giant", ZoneNames::TABLE);
    ASSERT_TRUE(mount && giant);
    const int epoch = game->getTurnEpoch();
    SADDLE_PAID(mount, token);
    EXPECT_TRUE(giant->hasSaddledMount(epoch, mount->getId()));
    GameEventStorage ges;
    ASSERT_EQ(undoMana(players[0], ges), Response::RespOk);
    EXPECT_FALSE(giant->getTapped());
    EXPECT_FALSE(giant->hasSaddledMount(epoch, mount->getId()));
    EXPECT_EQ(giant->getSaddlerEpoch(), -1);
}

TEST_F(SaddleTest, TheSaddlerRecordEndsWithTheTurnAndWhenTheCreatureLeaves)
{
    startGame();
    Server_Card *mount = put(players[0], "Test Mount", ZoneNames::TABLE);
    Server_Card *giant = put(players[0], "Test Giant", ZoneNames::TABLE);
    ASSERT_TRUE(mount && giant);
    SADDLE_PAID(mount, token);
    ASSERT_TRUE(giant->hasSaddledMount(game->getTurnEpoch(), mount->getId()));
    const CardRulesState snapshot = giant->snapshotRules();
    game->setActivePlayer(1);
    EXPECT_FALSE(giant->hasSaddledMount(game->getTurnEpoch(), mount->getId()));
    giant->restoreRules(snapshot);
    EXPECT_NE(giant->getSaddlerEpoch(), -1) << "the snapshot carries the record";
}

} // namespace
