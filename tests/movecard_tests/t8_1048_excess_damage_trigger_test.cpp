/** @file t8_1048_excess_damage_trigger_test.cpp
 *  @brief t8-1048: Mode$ ExcessDamage trigger (Toralf, God of Fury; Aegar; Fall of Cair Andros; Magmatic Galleon):
 * t8-1048: Mode$ ExcessDamage trigger (Toralf, God of Fury; Aegar; Fall of Cair Andros; Magmatic Galleon) Uses made-up
 * scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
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
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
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
#include <libcockatrice/rules/triggers/damage_done.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// The global `RNG_Abstract *rng` is defined by the shared movecard_rng helper, not here.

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
    {"furnace", "Name:Test Furnace\nManaCost:3 R\nTypes:Creature Dragon\nPT:3/3\n"
                "T:Mode$ ExcessDamage | ValidTarget$ Creature.OppCtrl | CombatDamage$ False | "
                "TriggerZones$ Battlefield | Execute$ TrigGain | TriggerDescription$ Excess noncombat damage.\n"
                "SVar:TrigGain:DB$ GainLife | LifeAmount$ X\nSVar:X:TriggerCount$DamageAmount\n"},
    {"star", "Name:Test Star\nManaCost:2\nTypes:Creature Elemental\nPT:*/*\n"},
    {"brute", "Name:Test Brute\nManaCost:4 G\nTypes:Creature Beast\nPT:6/6\n"},
    {"wall", "Name:Test Wall\nManaCost:2\nTypes:Creature Wall\nPT:0/3\n"},
    {"fiveblast",
     "Name:Test Fiveblast\nManaCost:R\nTypes:Sorcery\nA:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 5\n"},
    {"twoblast", "Name:Test Twoblast\nManaCost:R\nTypes:Sorcery\nA:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 2\n"},
    {"threeblast",
     "Name:Test Threeblast\nManaCost:R\nTypes:Sorcery\nA:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 3\n"},
    {"gone", "Name:Test Gone\nManaCost:2\nTypes:Creature Elf\nPT:2/2\n"
             "T:Mode$ ExcessDamage | ValidTarget$ Creature.OppCtrl | Bogus$ True | Execute$ TrigGain\n"
             "SVar:TrigGain:DB$ GainLife | LifeAmount$ 1\n"},
    {"adder", "Name:Test Adder\nManaCost:1 G\nTypes:Creature Snake\nPT:3/3\nK:Deathtouch\n"},
    {"bulwark", "Name:Test Bulwark\nManaCost:4\nTypes:Creature Wall\nPT:0/5\n"},
    {"cub", "Name:Test Cub\nManaCost:1 G\nTypes:Creature Bear\nPT:1/1\n"},
    {"sourcedblast",
     "Name:Test Sourced Blast\nManaCost:G\nTypes:Sorcery\n"
     "A:SP$ TargetOnly | ValidTgts$ Creature.YouCtrl | SubAbility$ DBDamage\n"
     "SVar:DBDamage:DB$ DealDamage | ValidTgts$ Creature.OppCtrl | NumDmg$ 3 | DamageSource$ ParentTarget\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    deck.addCard("Test Twoblast", "main");
    for (const char *name : {"Test Furnace", "Test Wall", "Test Brute", "Test Fiveblast", "Test Threeblast",
                             "Test Twoblast", "Test Gone", "Test Star", "Test Adder", "Test Bulwark",
                             "Test Sourced Blast", "Test Cub"}) {
        deck.addCard(name, "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T81048ExcessDamageTriggerTest : public ::testing::Test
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

/// Casts @p spell (players[0]) at @p target and resolves it.
#define CAST_AT(spellName, target, ges)                                                                                \
    do {                                                                                                               \
        Server_Card *spell_ = put(players[0], spellName, ZoneNames::STACK);                                            \
        ASSERT_NE(spell_, nullptr);                                                                                    \
        Command_CreateArrow arrow_;                                                                                    \
        arrow_.set_start_player_id(players[0]->getPlayerId());                                                         \
        arrow_.set_start_zone(ZoneNames::STACK);                                                                       \
        arrow_.set_start_card_id(spell_->getId());                                                                     \
        arrow_.set_target_player_id(players[1]->getPlayerId());                                                        \
        arrow_.set_target_zone(ZoneNames::TABLE);                                                                      \
        arrow_.set_target_card_id((target)->getId());                                                                  \
        ResponseContainer rcArrow_(0);                                                                                 \
        GameEventStorage gesArrow_;                                                                                    \
        ASSERT_EQ(players[0]->cmdCreateArrow(arrow_, rcArrow_, gesArrow_), Response::RespOk);                          \
        ASSERT_EQ(resolve(players[0], spell_, ges), Response::RespOk);                                                 \
    } while (false)

static QList<Server_Card *> offersOf(Server_Player *player)
{
    QList<Server_Card *> result;
    for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
        if (card->isOfferedTrigger()) {
            result.append(card);
        }
    }
    return result;
}

TEST_F(T81048ExcessDamageTriggerTest, ExcessNoncombatDamageOffersTheTriggerWithTheExcessAmount)
{
    startGame();
    put(players[0], "Test Furnace");
    Server_Card *wall = put(players[1], "Test Wall");
    GameEventStorage ges;
    CAST_AT("Test Fiveblast", wall, ges);
    const QList<Server_Card *> offers = offersOf(players[0]);
    ASSERT_EQ(offers.size(), 1);
    const int before = players[0]->getLifeTotal();
    GameEventStorage g2;
    ASSERT_EQ(resolve(players[0], offers[0], g2), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), before + 2); // 5 damage to a 3-toughness creature: 2 excess
}

TEST_F(T81048ExcessDamageTriggerTest, ExactlyLethalDamageOffersNothing)
{
    startGame();
    put(players[0], "Test Furnace");
    Server_Card *wall = put(players[1], "Test Wall");
    GameEventStorage ges;
    CAST_AT("Test Threeblast", wall, ges);
    EXPECT_TRUE(offersOf(players[0]).isEmpty());
}

TEST_F(T81048ExcessDamageTriggerTest, ExcessUsesToughnessAtDamageTimeNotAfterTheCreatureDied)
{
    startGame();
    put(players[0], "Test Furnace");
    Server_Card *cub = put(players[1], "Test Cub");
    ASSERT_NE(cub, nullptr);
    ASSERT_TRUE(cub->setCounterByType(QStringLiteral("+1/+1"), 1));
    GameEventStorage ges;
    CAST_AT("Test Twoblast", cub, ges);
    EXPECT_TRUE(offersOf(players[0]).isEmpty())
        << "2 damage to a 2/2 with a +1/+1 counter is exactly lethal, though the dead card's printed toughness is 1";
}

TEST_F(T81048ExcessDamageTriggerTest, FallOfCairAndrosCountsDeathtouchExcessPastOnePoint)
{
    startGame();
    put(players[0], "Test Furnace");
    Server_Card *adder = put(players[0], "Test Adder");
    Server_Card *bulwark = put(players[1], "Test Bulwark");
    Server_Card *spell = put(players[0], "Test Sourced Blast", ZoneNames::STACK);
    ASSERT_TRUE(spell && adder && bulwark);
    const auto addArrow = [&](Server_Card *target) {
        Command_CreateArrow arrow;
        arrow.set_start_player_id(players[0]->getPlayerId());
        arrow.set_start_zone(ZoneNames::STACK);
        arrow.set_start_card_id(spell->getId());
        arrow.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        arrow.set_target_zone(target->getZone()->getName().toStdString());
        arrow.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage arrowGes;
        ASSERT_EQ(players[0]->cmdCreateArrow(arrow, rc, arrowGes), Response::RespOk);
    };
    addArrow(adder);
    addArrow(bulwark);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const QList<Server_Card *> offers = offersOf(players[0]);
    ASSERT_EQ(offers.size(), 1) << "3 deathtouch damage to a 5-toughness creature has 2 excess";
    const int before = players[0]->getLifeTotal();
    GameEventStorage g2;
    ASSERT_EQ(resolve(players[0], offers[0], g2), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), before + 2); // 3 damage: 1 is lethal from deathtouch, 2 excess
}

TEST_F(T81048ExcessDamageTriggerTest, UndoRemovesTheOffer)
{
    startGame();
    put(players[0], "Test Furnace");
    Server_Card *wall = put(players[1], "Test Wall");
    GameEventStorage ges;
    CAST_AT("Test Fiveblast", wall, ges);
    ASSERT_EQ(offersOf(players[0]).size(), 1);
    GameEventStorage g2;
    ASSERT_EQ(undoResolve(players[0], g2), Response::RespOk);
    EXPECT_TRUE(offersOf(players[0]).isEmpty());
}

TEST_F(T81048ExcessDamageTriggerTest, SecondHitCountsOnlyWhatTheFirstLeftOver)
{
    startGame();
    put(players[0], "Test Furnace");
    Server_Card *wall = put(players[1], "Test Wall");
    GameEventStorage g1;
    CAST_AT("Test Twoblast", wall, g1);
    EXPECT_TRUE(offersOf(players[0]).isEmpty()) << "2 damage to a 3-toughness creature is not excess";
    GameEventStorage g2;
    CAST_AT("Test Twoblast", wall, g2);
    const QList<Server_Card *> offers = offersOf(players[0]);
    ASSERT_EQ(offers.size(), 1) << "4 marked damage on a 3-toughness creature: 1 excess";
    const int before = players[0]->getLifeTotal();
    GameEventStorage g3;
    ASSERT_EQ(resolve(players[0], offers[0], g3), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), before + 1);
}

TEST_F(T81048ExcessDamageTriggerTest, PlaneswalkerTargetTermIsRefused)
{
    const auto spec = [](const char *target) {
        return rules::DamageDoneSpec::parse(rules::ScriptAbility::parse(
            QStringLiteral("Mode$ ExcessDamage | ValidTarget$ %1 | Execute$ X").arg(QLatin1String(target))));
    };
    EXPECT_TRUE(spec("Creature.OppCtrl").unsupported.isEmpty());
    EXPECT_FALSE(spec("Creature.OppCtrl,Planeswalker.OppCtrl").unsupported.isEmpty());
    EXPECT_FALSE(spec("Planeswalker.OppCtrl").unsupported.isEmpty());
    EXPECT_FALSE(spec("Card.OppCtrl").unsupported.isEmpty());
}

TEST_F(T81048ExcessDamageTriggerTest, DamagedByTargetTermIsRefused)
{
    // The offer path never fills in the damaged-by facts, so such a term could only silently never fire.
    const auto spec = rules::DamageDoneSpec::parse(rules::ScriptAbility::parse(
        QStringLiteral("Mode$ ExcessDamage | ValidTarget$ Creature.OppCtrl+DamagedBy | Execute$ X")));
    EXPECT_FALSE(spec.unsupported.isEmpty());
}

TEST_F(T81048ExcessDamageTriggerTest, UnknownToughnessWithoutAWatcherRecordsNothing)
{
    startGame();
    Server_Card *star = put(players[1], "Test Star");
    GameEventStorage ges;
    CAST_AT("Test Fiveblast", star, ges);
    for (const gaplog::GapRecord &gap : game->gapRecorder().snapshot().gaps) {
        EXPECT_FALSE(gap.code.contains(QStringLiteral("excess"))) << "no ExcessDamage watcher is in play";
    }
}

TEST_F(T81048ExcessDamageTriggerTest, UndoRestoresDamageDeathAndLife)
{
    startGame();
    put(players[0], "Test Furnace");
    Server_Card *wall = put(players[1], "Test Wall");
    const int life = players[0]->getLifeTotal();
    GameEventStorage ges;
    CAST_AT("Test Fiveblast", wall, ges);
    GameEventStorage g2;
    ASSERT_EQ(undoResolve(players[0], g2), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), life);
    bool onTable = false;
    for (const Server_Card *card : zone(players[1], ZoneNames::TABLE)->getCards()) {
        onTable = onTable || card == wall;
    }
    EXPECT_TRUE(onTable) << "the wall is back on the battlefield";
    for (const Server_Card *card : zone(players[1], ZoneNames::TABLE)->getCards()) {
        if (card->getName() == QLatin1String("Test Wall")) {
            EXPECT_EQ(card->getDamage(), 0);
        }
    }
}

TEST_F(T81048ExcessDamageTriggerTest, UnknownToughnessIsRecordedAsARefusalNotDropped)
{
    startGame();
    put(players[0], "Test Furnace");
    Server_Card *star = put(players[1], "Test Star");
    GameEventStorage ges;
    CAST_AT("Test Fiveblast", star, ges);
    EXPECT_TRUE(offersOf(players[0]).isEmpty());
    bool recorded = false;
    for (const gaplog::GapRecord &gap : game->gapRecorder().snapshot().gaps) {
        recorded = recorded || gap.code.contains(QStringLiteral("excess"));
    }
    EXPECT_TRUE(recorded) << "an ExcessDamage watcher that cannot be judged must be reported, not silently skipped";
}

TEST_F(T81048ExcessDamageTriggerTest, UnsupportedParamStaysManual)
{
    startGame();
    put(players[0], "Test Gone");
    Server_Card *wall = put(players[1], "Test Wall");
    GameEventStorage ges;
    CAST_AT("Test Fiveblast", wall, ges);
    EXPECT_TRUE(offersOf(players[0]).isEmpty());
}

TEST_F(T81048ExcessDamageTriggerTest, CombatDamageDoesNotTriggerANoncombatWatcher)
{
    startGame();
    put(players[0], "Test Furnace");
    Server_Card *brute = put(players[0], "Test Brute");
    Server_Card *wall = put(players[1], "Test Wall");
    game->setActivePhase(5);
    Command_DeclareAttacker attack;
    attack.set_card_id(brute->getId());
    attack.set_defender_player_id(players[1]->getPlayerId());
    attack.set_defender_card_id(-1);
    ResponseContainer rc(0);
    GameEventStorage g1;
    ASSERT_EQ(players[0]->cmdDeclareAttacker(attack, rc, g1), Response::RespOk);
    Command_ConfirmCombat confirm;
    confirm.set_step(Command_ConfirmCombat::ATTACKERS);
    GameEventStorage g2;
    ASSERT_EQ(players[0]->cmdConfirmCombat(confirm, rc, g2), Response::RespOk);
    game->setActivePhase(6);
    Command_DeclareBlocker block;
    block.set_card_id(wall->getId());
    block.set_attacker_player_id(0);
    block.set_attacker_card_id(brute->getId());
    GameEventStorage g3;
    ASSERT_EQ(players[1]->cmdDeclareBlocker(block, rc, g3), Response::RespOk);
    Command_ConfirmCombat blocks;
    blocks.set_step(Command_ConfirmCombat::BLOCKERS);
    GameEventStorage g4;
    ASSERT_EQ(players[1]->cmdConfirmCombat(blocks, rc, g4), Response::RespOk);
    Command_DealCombatDamage deal;
    GameEventStorage g5;
    ASSERT_EQ(players[0]->cmdDealCombatDamage(deal, rc, g5), Response::RespOk);
    bool wallDied = false;
    for (const Server_Card *card : zone(players[1], ZoneNames::GRAVE)->getCards()) {
        wallDied = wallDied || card->getName() == QLatin1String("Test Wall");
    }
    EXPECT_TRUE(wallDied) << "combat must have dealt lethal damage to the blocker";
    EXPECT_TRUE(offersOf(players[0]).isEmpty()) << "6 combat damage to a 3-toughness blocker is not noncombat";
}

} // namespace
