/** @file train_t8_501_mana_abilities_that_target_test.cpp
 *  @brief t8-501: a mana ability that targets is not a mana ability (CR 605.1a). It is activated on the
 *         stack, its target is chosen there, and resolving it gives the mana to that target.
 *         Uses made-up scripts only.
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

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    // Targets, so it is no mana ability: activated on the stack (The Warring Triad shape).
    {"seer", "Name:Test Seer\nManaCost:1\nTypes:Artifact\n"
             "A:AB$ Mana | Cost$ T | ValidTgts$ Player | Produced$ G\n"},
    // The target is on a later step: no mana ability either.
    {"pinger", "Name:Test Pinger\nManaCost:1\nTypes:Artifact\n"
               "A:AB$ Mana | Cost$ T | Produced$ C | SubAbility$ DBHit\n"
               "SVar:DBHit:DB$ DealDamage | ValidTgts$ Player | NumDmg$ 2\n"},
    // No target: still a mana ability, tapped through Command_TapForMana.
    {"rock", "Name:Test Rock\nManaCost:1\nTypes:Artifact\nA:AB$ Mana | Cost$ T | Produced$ C\n"},
    // Targets, and its cost is one the mana path does not pay: checkAbility refuses it (Radiant Lotus's shape).
    {"lotus", "Name:Test Lotus\nManaCost:0\nTypes:Artifact\n"
              "A:AB$ Mana | Cost$ Sac<X/Artifact> | ValidTgts$ Player | Produced$ G\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (const auto &[path, text] : kScripts) {
        const QString name = QString::fromUtf8(text).section(QLatin1Char('\n'), 0, 0).mid(5);
        if (name != QLatin1String("Test Bear")) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class ManaAbilitiesThatTargetTest : public ::testing::Test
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
                          .commanderRules = false,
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

    static Response::ResponseCode
    activate(Server_Player *player, Server_Card *source, int abilityIndex, bool payCost, GameEventStorage &ges)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(source->getId());
        cmd.set_ability_index(abilityIndex);
        cmd.set_pay_cost(payCost);
        ResponseContainer rc(0);
        return player->cmdActivateAbility(cmd, rc, ges);
    }

    static Server_Card *offeredAbility(Server_Player *player)
    {
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedAbility()) {
                return card;
            }
        }
        return nullptr;
    }

    static void aim(Server_Player *caster, Server_Card *ability, Server_Player *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(caster->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(ability->getId());
        cmd.set_target_player_id(target->getPlayerId());
        cmd.set_target_card_id(-1);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(caster->cmdCreateArrow(cmd, rc, ges), Response::RespOk);
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static int pool(Server_Player *player, const QString &counterName)
    {
        for (const Server_Counter *c : player->getCounters()) {
            if (c->getName() == counterName) {
                return c->getCount();
            }
        }
        return 0;
    }
};

TEST_F(ManaAbilitiesThatTargetTest, TargetingManaAbilityGoesOnTheStackAndFeedsItsTarget)
{
    startGame();
    Server_Card *seer = put(players[0], "Test Seer");
    ASSERT_NE(seer, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(activate(players[0], seer, 0, true, ges), Response::RespOk) << "activated on the stack";
    Server_Card *ability = offeredAbility(players[0]);
    ASSERT_NE(ability, nullptr);
    // On the stack, so players can respond: no mana before it resolves.
    EXPECT_EQ(pool(players[0], "g"), 0);
    EXPECT_EQ(pool(players[1], "g"), 0);
    aim(players[0], ability, players[1]);
    GameEventStorage resolveGes;
    ASSERT_EQ(resolve(players[0], ability, resolveGes), Response::RespOk);
    EXPECT_EQ(pool(players[1], "g"), 1) << "the target player gets the mana";
    EXPECT_EQ(pool(players[0], "g"), 0);
    // The resolve undoes as one unit: the mana goes back.
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(pool(players[1], "g"), 0);
    // The printed {T} is still the player's to tap by hand (CostPayer says so); the ability resolves either way.
}

TEST_F(ManaAbilitiesThatTargetTest, ATargetOnALaterStepIsHitWhileTheControllerGetsTheMana)
{
    startGame();
    Server_Card *pinger = put(players[0], "Test Pinger");
    ASSERT_NE(pinger, nullptr);
    const int life = players[1]->getLifeTotal();
    GameEventStorage ges;
    ASSERT_EQ(activate(players[0], pinger, 0, true, ges), Response::RespOk);
    Server_Card *ability = offeredAbility(players[0]);
    ASSERT_NE(ability, nullptr);
    EXPECT_EQ(pool(players[0], "x"), 0) << "no mana before it resolves";
    aim(players[0], ability, players[1]);
    GameEventStorage resolveGes;
    ASSERT_EQ(resolve(players[0], ability, resolveGes), Response::RespOk);
    EXPECT_EQ(pool(players[0], "x"), 1);
    EXPECT_EQ(pool(players[1], "x"), 0);
    EXPECT_EQ(players[1]->getLifeTotal(), life - 2);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(pool(players[0], "x"), 0);
    EXPECT_EQ(players[1]->getLifeTotal(), life);
}

TEST_F(ManaAbilitiesThatTargetTest, TargetingManaAbilityMayTargetItself)
{
    startGame();
    Server_Card *seer = put(players[0], "Test Seer");
    ASSERT_NE(seer, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(activate(players[0], seer, 0, true, ges), Response::RespOk);
    Server_Card *ability = offeredAbility(players[0]);
    ASSERT_NE(ability, nullptr);
    aim(players[0], ability, players[0]);
    GameEventStorage resolveGes;
    ASSERT_EQ(resolve(players[0], ability, resolveGes), Response::RespOk);
    EXPECT_EQ(pool(players[0], "g"), 1);
}

// GAP-LOG: a targeted Mana line is activated on the stack, so its refusal is a gap like any other activation's. It
// must not be dropped as if every Mana line were a mana ability.
TEST_F(ManaAbilitiesThatTargetTest, RefusedTargetingManaAbilityIsLoggedAsAGap)
{
    startGame();
    Server_Card *lotus = put(players[0], "Test Lotus");
    ASSERT_NE(lotus, nullptr);
    GameEventStorage ges;
    EXPECT_EQ(activate(players[0], lotus, 0, true, ges), Response::RespFunctionNotAllowed);

    QStringList gaps;
    for (const gaplog::GapRecord &gap : game->gapRecorder().snapshot().gaps) {
        if (gap.card == lotus->getName()) {
            gaps << gap.code;
        }
    }
    EXPECT_TRUE(gaps.contains(QStringLiteral("mana-cost:Sac<X/Artifact>")))
        << "the refusal of a targeted Mana line reaches the gap log: " << gaps.join(QLatin1Char(',')).toStdString();
}

TEST_F(ManaAbilitiesThatTargetTest, PlainManaAbilityIsStillTappedForMana)
{
    startGame();
    Server_Card *rock = put(players[0], "Test Rock");
    ASSERT_NE(rock, nullptr);
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_TapForMana::ext);
    cmd->set_card_id(rock->getId());
    cmd->set_ability_index(0);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->processGameCommand(command, rc, ges), Response::RespOk);
    EXPECT_TRUE(rock->getTapped());
    EXPECT_EQ(pool(players[0], "x"), 1); // the colourless pool counter
}

} // namespace
