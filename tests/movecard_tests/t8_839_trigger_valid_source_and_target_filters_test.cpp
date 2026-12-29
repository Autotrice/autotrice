/** @file t8_839_trigger_valid_source_and_target_filters_test.cpp
 *  @brief BecomesTarget ValidSource$ naming an ability kind (Activated, Triggered) or an ability's host card
 *         (Ability.Land+named<X>+YouCtrl, Activated.Creature+Other) is judged against the ability on the stack.
 *         Uses made-up scripts only.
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
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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
    {"hojo", "Name:Test Hojo\nManaCost:2\nTypes:Creature Mouse\nPT:2/2\n"
             "T:Mode$ BecomesTarget | ValidTarget$ Creature.YouCtrl | ValidSource$ Activated | "
             "TriggerZones$ Battlefield | Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"trig", "Name:Test Trig\nManaCost:2\nTypes:Creature Mouse\nPT:2/2\n"
             "T:Mode$ BecomesTarget | ValidTarget$ Creature.YouCtrl | ValidSource$ Triggered | "
             "TriggerZones$ Battlefield | Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"warden",
     "Name:Test Warden\nManaCost:2\nTypes:Creature Mouse\nPT:2/2\n"
     "T:Mode$ BecomesTarget | ValidSource$ Ability.Land+namedTest Maze+YouCtrl | ValidTarget$ Creature.Other | "
     "TriggerZones$ Battlefield | Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"artisan", "Name:Test Artisan\nManaCost:2\nTypes:Creature Mouse\nPT:2/2\n"
                "T:Mode$ BecomesTarget | ValidSource$ Activated.Creature+Other+namedTest Artisan | ValidTarget$ "
                "Creature.YouCtrl | "
                "TriggerZones$ Battlefield | Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"spelltgt", "Name:Test SpellTgt\nManaCost:2\nTypes:Creature Mouse\nPT:2/2\n"
                 "T:Mode$ BecomesTarget | ValidSource$ Activated | ValidTarget$ Spell | "
                 "TriggerZones$ Battlefield | Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"backup", "Name:Test Backup\nManaCost:2\nTypes:Creature Mouse\nPT:2/2\n"
               "T:Mode$ BecomesTarget | ValidTarget$ Creature.YouCtrl | ValidSource$ Ability.Backup | "
               "TriggerZones$ Battlefield | Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"kaust", "Name:Test Kaust\nManaCost:2\nTypes:Creature Mouse\nPT:2/2\n"
              "T:Mode$ DamageDone | ValidSource$ Creature.YouCtrl+turnedFaceUpThisTurn | ValidTarget$ Player | "
              "CombatDamage$ True | TriggerZones$ Battlefield | Execute$ TrigLife\n"
              "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"maze", "Name:Test Maze\nTypes:Land\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard(i < 4    ? "Test Hojo"
                     : i < 8  ? "Test Trig"
                     : i < 12 ? "Test Warden"
                     : i < 14 ? "Test Artisan"
                     : i < 16 ? "Test Backup"
                     : i < 20 ? "Test Maze"
                     : i < 24 ? "Test Bear"
                     : i < 26 ? "Test Kaust"
                     : i < 29 ? "Test Bolt"
                              : "Test SpellTgt",
                     "main");
    }
    return deck.writeToString_Native().toStdString();
}

class TriggerValidSourceTest : public ::testing::Test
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

    void startGame(bool commander = false, bool automate = true)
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
                          .commanderRules = commander,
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
};

/// `from` owns the stack the spell sits on and draws the arrow to @p target on @p to's battlefield.
Response::ResponseCode
arrow(Server_Game *game, Server_Player *from, Server_Card *spell, Server_Player *to, Server_Card *target)
{
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
    cmd->set_start_player_id(from->getPlayerId());
    cmd->set_start_zone(ZoneNames::STACK);
    cmd->set_start_card_id(spell->getId());
    cmd->set_target_player_id(to->getPlayerId());
    cmd->set_target_zone(ZoneNames::TABLE);
    cmd->set_target_card_id(target->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    const Response::ResponseCode code = from->processGameCommand(command, rc, ges);
    ges.sendToGame(game);
    return code;
}

int offerCount(Server_Player *player)
{
    int n = 0;
    for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
        n += card->isOfferedTrigger() && !card->isOfferedAbility() ? 1 : 0; // not our own ability tokens
    }
    return n;
}

TEST_F(TriggerValidSourceTest, ActivatedSourceOffersForActivatedAbilityOnly)
{
    startGame();
    Server_Card *hojo = put(players[0], "Test Hojo");
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *host = put(players[1], "Test Bear");
    ASSERT_TRUE(hojo && bear && host);
    Server_Card *activated = put(players[1], "Test Bolt", ZoneNames::STACK);
    activated->setOfferedAbility(0, host);
    ASSERT_EQ(arrow(game, players[1], activated, players[0], bear), Response::RespOk);
    EXPECT_EQ(offerCount(players[0]), 1) << "an activated ability targeting a creature you control";
    Server_Card *triggered = put(players[1], "Test Bolt", ZoneNames::STACK);
    triggered->setOfferedTrigger(0, host);
    ASSERT_EQ(arrow(game, players[1], triggered, players[0], bear), Response::RespOk);
    EXPECT_EQ(offerCount(players[0]), 1) << "a triggered ability is not an Activated source";
    Server_Card *spell = put(players[1], "Test Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrow(game, players[1], spell, players[0], bear), Response::RespOk);
    EXPECT_EQ(offerCount(players[0]), 1) << "a spell is not an Activated source";
}

TEST_F(TriggerValidSourceTest, TriggeredSourceOffersForTriggeredAbilityOnly)
{
    startGame();
    Server_Card *watcher = put(players[0], "Test Trig");
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *host = put(players[1], "Test Bear");
    ASSERT_TRUE(watcher && bear && host);
    Server_Card *activated = put(players[1], "Test Bolt", ZoneNames::STACK);
    activated->setOfferedAbility(0, host);
    ASSERT_EQ(arrow(game, players[1], activated, players[0], bear), Response::RespOk);
    EXPECT_EQ(offerCount(players[0]), 0);
    Server_Card *triggered = put(players[1], "Test Bolt", ZoneNames::STACK);
    triggered->setOfferedTrigger(0, host);
    ASSERT_EQ(arrow(game, players[1], triggered, players[0], bear), Response::RespOk);
    EXPECT_EQ(offerCount(players[0]), 1);
}

TEST_F(TriggerValidSourceTest, AbilityOfANamedLandYouControl)
{
    startGame();
    Server_Card *warden = put(players[0], "Test Warden");
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *maze = put(players[0], "Test Maze");
    Server_Card *theirMaze = put(players[1], "Test Maze");
    Server_Card *notLand = put(players[0], "Test Bear");
    ASSERT_TRUE(warden && bear && maze && theirMaze && notLand);
    Server_Card *theirs = put(players[1], "Test Bolt", ZoneNames::STACK);
    theirs->setOfferedAbility(0, theirMaze);
    ASSERT_EQ(arrow(game, players[1], theirs, players[1], bear), Response::RespOk);
    EXPECT_EQ(offerCount(players[0]), 0) << "the land is not yours";
    Server_Card *wrong = put(players[0], "Test Bolt", ZoneNames::STACK);
    wrong->setOfferedAbility(0, notLand);
    ASSERT_EQ(arrow(game, players[0], wrong, players[1], bear), Response::RespOk);
    EXPECT_EQ(offerCount(players[0]), 0) << "the host is not a land named Test Maze";
    Server_Card *own = put(players[0], "Test Bolt", ZoneNames::STACK);
    own->setOfferedAbility(0, maze);
    ASSERT_EQ(arrow(game, players[0], own, players[0], warden), Response::RespOk);
    EXPECT_EQ(offerCount(players[0]), 0) << "ValidTarget$ Creature.Other excludes the watcher";
    ASSERT_EQ(arrow(game, players[0], own, players[1], bear), Response::RespOk);
    EXPECT_EQ(offerCount(players[0]), 1) << "an ability of your land named Test Maze targets another creature";
}

TEST_F(TriggerValidSourceTest, BackupAbilityStaysManual)
{
    startGame();
    Server_Card *watcher = put(players[0], "Test Backup");
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *host = put(players[1], "Test Bear");
    ASSERT_TRUE(watcher && bear && host);
    Server_Card *activated = put(players[1], "Test Bolt", ZoneNames::STACK);
    activated->setOfferedAbility(0, host);
    ASSERT_EQ(arrow(game, players[1], activated, players[0], bear), Response::RespOk);
    EXPECT_EQ(offerCount(players[0]), 0) << "no fact names a backup ability, so the trigger is never offered";
}

TEST_F(TriggerValidSourceTest, OtherSourceExcludesTheWatcherItself)
{
    startGame();
    Server_Card *watcher = put(players[0], "Test Artisan");
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *other = put(players[1], "Test Artisan");
    ASSERT_TRUE(watcher && bear && other);
    Server_Card *own = put(players[1], "Test Bolt", ZoneNames::STACK);
    own->setOfferedAbility(0, watcher);
    ASSERT_EQ(arrow(game, players[1], own, players[0], bear), Response::RespOk);
    EXPECT_EQ(offerCount(players[0]), 0) << "the watcher's own ability is not Other";
    Server_Card *foreign = put(players[1], "Test Bolt", ZoneNames::STACK);
    foreign->setOfferedAbility(0, other);
    ASSERT_EQ(arrow(game, players[1], foreign, players[0], bear), Response::RespOk);
    EXPECT_EQ(offerCount(players[0]), 1) << "another Test Artisan's activated ability";
}

TEST_F(TriggerValidSourceTest, SpellTargetStaysManual)
{
    startGame();
    Server_Card *watcher = put(players[0], "Test SpellTgt");
    Server_Card *host = put(players[1], "Test Bear");
    ASSERT_TRUE(watcher && host);
    Server_Card *spell = put(players[0], "Test Bolt", ZoneNames::STACK);
    Server_Card *activated = put(players[1], "Test Bolt", ZoneNames::STACK);
    activated->setOfferedAbility(0, host);
    arrow(game, players[1], activated, players[0], spell);
    EXPECT_EQ(offerCount(players[0]), 0) << "a spell as the target is never offered";
}

/// Player 0 attacks player 1 with @p attacker, unblocked, up to the combat damage.
void attackAndDeal(Server_Game *game, Server_Player *p0, Server_Player *p1, Server_Card *attacker)
{
    game->setActivePhase(5); // declare attackers
    attacker->setPT("2/2");
    ResponseContainer rc(0);
    Command_DeclareAttacker attack;
    attack.set_card_id(attacker->getId());
    attack.set_defender_player_id(p1->getPlayerId());
    attack.set_defender_card_id(-1);
    GameEventStorage ges;
    ASSERT_EQ(p0->cmdDeclareAttacker(attack, rc, ges), Response::RespOk);
    Command_ConfirmCombat confirm;
    confirm.set_step(Command_ConfirmCombat::ATTACKERS);
    ASSERT_EQ(p0->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
    game->setActivePhase(6); // declare blockers
    confirm.set_step(Command_ConfirmCombat::BLOCKERS);
    ASSERT_EQ(p1->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
    Command_DealCombatDamage damage;
    GameEventStorage dealt;
    ASSERT_EQ(p0->cmdDealCombatDamage(damage, rc, dealt), Response::RespOk);
    dealt.sendToGame(game);
}

Response::ResponseCode flipUp(Server_Player *p, Server_Card *card)
{
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_FlipCard::ext);
    cmd->set_zone(ZoneNames::TABLE);
    cmd->set_card_id(card->getId());
    cmd->set_face_down(false);
    cmd->set_pay_cost(false);
    ResponseContainer rc(0);
    GameEventStorage ges;
    return p->processGameCommand(command, rc, ges);
}

TEST_F(TriggerValidSourceTest, TurnedFaceUpThisTurnSourceDealsCombatDamage)
{
    startGame();
    Server_Card *kaust = put(players[0], "Test Kaust");
    Server_Card *plain = put(players[0], "Test Bear");
    ASSERT_TRUE(kaust && plain);
    attackAndDeal(game, players[0], players[1], plain);
    EXPECT_EQ(offerCount(players[0]), 0) << "a creature never turned face up does not match";
}

TEST_F(TriggerValidSourceTest, TurnedFaceUpThisTurnCreatureOffers)
{
    startGame();
    Server_Card *kaust = put(players[0], "Test Kaust");
    Server_Card *morph = put(players[0], "Test Bear");
    ASSERT_TRUE(kaust && morph);
    morph->setFaceDown(true);
    ASSERT_EQ(flipUp(players[0], morph), Response::RespOk);
    attackAndDeal(game, players[0], players[1], morph);
    EXPECT_EQ(offerCount(players[0]), 1) << "a creature turned face up this turn dealt combat damage";
}

} // namespace
