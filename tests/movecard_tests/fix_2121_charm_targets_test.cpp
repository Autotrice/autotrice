/** @file fix_2121_charm_targets_test.cpp
 *  @brief Charm: match each arrow to its own mode when the modes target different kinds (#2121).
 *         The Will of the Mardu shape: one mode targets a player, the other a creature; both modes are
 *         chosen and the arrows may be drawn in either order. Made-up scripts only.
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
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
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

// The Will of the Mardu shape: a Charm whose first mode only targets a player (TargetOnly) and whose
// second mode targets a creature (DealDamage). The player mode makes two tokens; the creature mode
// deals two damage. The commander on the caster's battlefield makes the mode count two.
const char *kScripts[][2] = {
    {"charm", "Name:Test Charm\nManaCost:2 W\nTypes:Instant\n"
              "A:SP$ Charm | MinCharmNum$ 1 | CharmNum$ Count$Compare X GE1.2.1 | Choices$ DBTarget,DBDamage\n"
              "SVar:DBTarget:DB$ TargetOnly | ValidTgts$ Player | SubAbility$ DBToken\n"
              "SVar:DBToken:DB$ Token | TokenAmount$ 2 | TokenScript$ w_1_1_test | TokenOwner$ You | "
              "SubAbility$ DBDrain\n"
              "SVar:DBDrain:DB$ LoseLife | Defined$ TargetedPlayer | LifeAmount$ 1\n"
              "SVar:DBDamage:DB$ DealDamage | ValidTgts$ Creature | NumDmg$ 2\n"
              "SVar:X:Count$Valid Card.IsCommander+YouCtrl\n"},
    {"charm_perm", "Name:Test Charm Relic\nManaCost:2\nTypes:Artifact\n"
                   "A:AB$ Charm | Cost$ T | CharmNum$ 2 | Choices$ DBDestroyArt,DBDamage\n"
                   "SVar:DBDestroyArt:DB$ Destroy | ValidTgts$ Artifact\n"
                   "SVar:DBDamage:DB$ DealDamage | ValidTgts$ Creature | NumDmg$ 2\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"golem", "Name:Test Golem\nManaCost:4\nTypes:Creature Golem\nPT:4/4\n"},
    {"relic", "Name:Test Relic\nManaCost:1\nTypes:Artifact\n"},
    {"veil", "Name:Test Veil\nManaCost:1 G\nTypes:Instant\nA:SP$ Pump | ValidTgts$ Creature | KW$ Hexproof\n"},
};

const char *kTokenScripts[][2] = {
    {"w_1_1_test", "Name:Test Soldier Token\nColors:white\nTypes:Creature Soldier\nPT:1/1\nOracle:\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Charm", "main");
    deck.addCard("Test Charm Relic", "main");
    deck.addCard("Test Relic", "main");
    for (int i = 0; i < 2; ++i) {
        deck.addCard("Test Veil", "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Golem", "main");
    }
    return deck.writeToString_Native().toStdString();
}

Event_PromptRequest requestOf(const GameEventStorage &ges)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_PromptRequest::ext)) {
            return event.GetExtension(Event_PromptRequest::ext);
        }
    }
    return {};
}

QString refusalOf(const GameEventStorage &ges)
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

class Fix2121CharmTargetsTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (const auto &[path, text] : kTokenScripts) {
            server.library.addTokenScript(path, text);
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

    void startGame()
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
                          .commanderRules = true,
                          .automateCardEffects = true};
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

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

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

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    static int count(Server_Player *player, const char *inZone, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : zone(player, inZone)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode
    answer(Server_Player *player, int promptId, const QList<int> &options, GameEventStorage &ges)
    {
        Command_PromptResponse reply;
        reply.set_prompt_id(promptId);
        for (const int option : options) {
            reply.add_option(option);
        }
        ResponseContainer rc(0);
        return player->cmdPromptResponse(reply, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

// The Will of the Mardu shape: both modes chosen (the commander makes the count two), one arrow at a
// player and one at a creature, drawn player-first. Each arrow must be read by its own mode: the
// player mode makes two tokens for the caster and the creature mode deals two damage to the creature.
TEST_F(Fix2121CharmTargetsTest, PlayerArrowDrawnFirstIsReadByThePlayerMode)
{
    startGame();
    put(players[0], "Test Bear")->setCommander(true);
    Server_Card *golem = put(players[1], "Test Golem");
    Server_Card *spell = put(players[0], "Test Charm", ZoneNames::STACK);
    spell->setCastModes({QStringLiteral("DBTarget"), QStringLiteral("DBDamage")});
    ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, golem), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[1]), 39);
    EXPECT_EQ(golem->getDamage(), 2);
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_EQ(golem->getDamage(), 0);
}

// Same shape with the arrows drawn creature-first and the modes picked damage-first: the assignment
// must not depend on either order.
TEST_F(Fix2121CharmTargetsTest, CreatureArrowDrawnFirstIsReadByTheCreatureMode)
{
    startGame();
    put(players[0], "Test Bear")->setCommander(true);
    Server_Card *golem = put(players[2], "Test Golem");
    Server_Card *spell = put(players[0], "Test Charm", ZoneNames::STACK);
    GameEventStorage cast;
    game->openCastChoices(cast);
    const Event_PromptRequest ask = requestOf(cast);
    ASSERT_EQ(ask.prompt().kind(), ServerInfo_Prompt::PICK_MODE);
    GameEventStorage ans;
    ASSERT_EQ(answer(players[0], ask.prompt().prompt_id(), {1, 0}, ans), Response::RespOk);
    ASSERT_TRUE(spell->getCastModesChosen());
    ASSERT_EQ(spell->getCastModes(), QStringList({QStringLiteral("DBDamage"), QStringLiteral("DBTarget")}));
    ASSERT_EQ(arrow(players[0], spell, golem), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, players[2]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[2]), 39);
    EXPECT_EQ(golem->getDamage(), 2);
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(life(players[2]), 40);
    EXPECT_EQ(golem->getDamage(), 0);
}

// An arrow that fits no mode is dropped, leaving the mandatory player mode short with no vanished target:
// the spell is refused instead of resolving only the creature mode (#4418).
TEST_F(Fix2121CharmTargetsTest, AnArrowThatFitsNoModeLeavesItsMandatoryModeShortAndRefuses)
{
    startGame();
    put(players[0], "Test Bear")->setCommander(true);
    Server_Card *golem = put(players[1], "Test Golem");
    Server_Card *relic = put(players[1], "Test Relic");
    Server_Card *spell = put(players[0], "Test Charm", ZoneNames::STACK);
    spell->setCastModes({QStringLiteral("DBTarget"), QStringLiteral("DBDamage")});
    ASSERT_EQ(arrow(players[0], spell, golem), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, relic), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespContextError) << refusalOf(ges).toStdString();
    EXPECT_NE(refusalOf(ges).indexOf(QStringLiteral("usable arrows")), -1);
    EXPECT_EQ(golem->getDamage(), 0);
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_EQ(life(players[2]), 40);
}

// CR 608.2b: a chosen Charm mode's target that became illegal after its arrow was drawn is dropped while the other
// chosen mode still resolves (the Kolaghan's Command shape: creature hexproof in response, player mode still runs).
TEST_F(Fix2121CharmTargetsTest, CreatureArrowGainingHexproofInResponseLeavesTheOtherModeResolving)
{
    startGame();
    put(players[0], "Test Bear")->setCommander(true);
    Server_Card *golem = put(players[1], "Test Golem");
    Server_Card *spell = put(players[0], "Test Charm", ZoneNames::STACK);
    spell->setCastModes({QStringLiteral("DBTarget"), QStringLiteral("DBDamage")});
    ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, golem), Response::RespOk);
    Server_Card *veil = put(players[1], "Test Veil", ZoneNames::STACK);
    ASSERT_NE(veil, nullptr);
    ASSERT_EQ(arrow(players[1], veil, golem), Response::RespOk);
    GameEventStorage veilGes;
    ASSERT_EQ(resolve(players[1], veil, veilGes), Response::RespOk) << refusalOf(veilGes).toStdString();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[1]), 39);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Soldier Token"), 2);
    EXPECT_EQ(golem->getDamage(), 0);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Charm"), 1);
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Soldier Token"), 0);
}

// CR 608.2b: an activated Charm ability's arrows are unjudged at draw; when one mode's target gains hexproof in
// response, the other mode still resolves instead of being refused.
TEST_F(Fix2121CharmTargetsTest, ActivatedCharmWithCreatureGainingHexproofResolvesRemainingMode)
{
    startGame();
    Server_Card *source = put(players[0], "Test Charm Relic");
    Server_Card *relic = put(players[1], "Test Relic");
    Server_Card *golem = put(players[1], "Test Golem");
    Server_Card *spare = put(players[1], "Test Bear"); // keeps the creature mode legally choosable after hexproof
    ASSERT_TRUE(source && relic && golem && spare);
    Command_ActivateAbility activateCmd;
    activateCmd.set_card_id(source->getId());
    activateCmd.set_ability_index(0);
    ResponseContainer rc(0);
    GameEventStorage actGes;
    ASSERT_EQ(players[0]->cmdActivateAbility(activateCmd, rc, actGes), Response::RespOk)
        << refusalOf(actGes).toStdString();
    Server_Card *ability = nullptr;
    for (Server_Card *each : zone(players[0], ZoneNames::STACK)->getCards()) {
        if (each->isOfferedAbility()) {
            ability = each;
        }
    }
    ASSERT_NE(ability, nullptr);
    ASSERT_EQ(arrow(players[0], ability, relic), Response::RespOk);
    ASSERT_EQ(arrow(players[0], ability, golem), Response::RespOk);
    Server_Card *veil = put(players[1], "Test Veil", ZoneNames::STACK);
    ASSERT_NE(veil, nullptr);
    ASSERT_EQ(arrow(players[1], veil, golem), Response::RespOk);
    GameEventStorage veilGes;
    ASSERT_EQ(resolve(players[1], veil, veilGes), Response::RespOk) << refusalOf(veilGes).toStdString();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], ability, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage ansGes;
    ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {0, 1}, ansGes), Response::RespOk)
        << refusalOf(ansGes).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Relic"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Golem"), 1);
    EXPECT_EQ(golem->getDamage(), 0);
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Relic"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Golem"), 1);
}

} // namespace
