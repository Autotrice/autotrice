/** @file t8_482_damage_to_a_creature_replaced_by_other_test.cpp
 *  @brief TRAIN-T8-482-DAMAGE-TO-A-CREATURE-REPLACED-BY-OTHER: Focused slice tests
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "player_edit_helpers.h"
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
    // Damage to this creature is replaced by its controller's ... source controller's draw.
    {"swans", "Name:Test Swans\nManaCost:2 U\nTypes:Creature Bird\nPT:4/3\n"
              "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Card.Self | ReplaceWith$ DBDraw | "
              "PreventionEffect$ True | ExecuteMode$ PerSource\n"
              "SVar:DBDraw:DB$ Draw | NumCards$ X | Defined$ ReplacedSourceController\n"
              "SVar:X:ReplaceCount$DamageAmount\n"},
    // The damage is still dealt (ReplacementResult$ Updated), but the damage already on it is healed first.
    {"healer", "Name:Test Healer\nManaCost:1 W\nTypes:Creature Human\nPT:2/10\n"
               "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Card.Self | ReplaceWith$ Healing | "
               "ReplacementResult$ Updated\n"
               "SVar:Healing:DB$ HealDamage | Defined$ ReplacedTarget\n"},
    // Damage dealt to another creature is prevented and that creature is shuffled into its owner's library.
    {"shuffler", "Name:Test Shuffler\nManaCost:1 U\nTypes:Creature Angel\nPT:2/2\n"
                 "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidSource$ Card | ValidTarget$ Creature.Other | "
                 "ReplaceWith$ ShuffleCreature | AlwaysReplace$ True | PreventionEffect$ True\n"
                 "SVar:ShuffleCreature:DB$ ChangeZone | Defined$ ReplacedTarget | Origin$ Battlefield | "
                 "Destination$ Library | Shuffle$ True\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3\n"},
    {"doubler", "Name:Test Doubler\nManaCost:2 R\nTypes:Artifact\nR:Event$ DamageDone | ActiveZones$ Battlefield | "
                "ValidTarget$ Permanent,Player | ReplaceWith$ DmgTwice\n"
                "SVar:DmgTwice:DB$ ReplaceEffect | VarName$ DamageAmount | VarValue$ X\n"
                "SVar:X:ReplaceCount$DamageAmount/Twice\n"},
    {"torment", "Name:Test Torment\nManaCost:2 R\nTypes:Artifact\nS:Mode$ CantPreventDamage\n"},
    // Triggers on the damage dealt to it.
    {"dog", "Name:Test Dog\nManaCost:G\nTypes:Creature Dog\nPT:2/2\n"
            "T:Mode$ DamageDone | ValidSource$ Creature | ValidTarget$ Card.Self | CombatDamage$ True | "
            "Execute$ TrigLife | TriggerDescription$ Whenever CARDNAME is dealt combat damage, gain 1 life.\n"
            "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Swans", "Test Swans", "Test Healer", "Test Shuffler", "Test Shuffler", "Test Bolt",
                             "Test Bolt", "Test Torment", "Test Doubler", "Test Dog"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 25; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8482DamageToACreatureReplacedByOtherTest : public ::testing::Test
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

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_ArrowTarget *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        if (auto *card = dynamic_cast<Server_Card *>(target)) {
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

    /// Casts @p name from @p caster at @p target and resolves it.
    Response::ResponseCode
    cast(Server_Player *caster, const char *name, Server_ArrowTarget *target, GameEventStorage &ges)
    {
        Server_Card *spell = put(caster, name, ZoneNames::STACK);
        if (!spell) {
            return Response::RespNameNotFound;
        }
        EXPECT_EQ(arrow(caster, spell, target), Response::RespOk);
        return resolve(caster, spell, ges);
    }

    static int size(Server_Player *player, const char *zoneName)
    {
        Server_CardZone *z = zone(player, zoneName);
        return z ? int(z->getCards().size()) : 0;
    }

    /// Player 0's @p attackers attack player 1, the first one blocked by @p blocker when given; damage is dealt.
    Response::ResponseCode fight(const QList<Server_Card *> &attackers, Server_Card *blocker, GameEventStorage &out)
    {
        ResponseContainer rc(0);
        Command_ConfirmCombat confirm;
        game->setActivePhase(5);
        for (Server_Card *attacker : attackers) {
            Command_DeclareAttacker attack;
            attack.set_card_id(attacker->getId());
            attack.set_defender_player_id(players[1]->getPlayerId());
            attack.set_defender_card_id(-1);
            EXPECT_EQ(players[0]->cmdDeclareAttacker(attack, rc, out), Response::RespOk);
        }
        confirm.set_step(Command_ConfirmCombat::ATTACKERS);
        EXPECT_EQ(players[0]->cmdConfirmCombat(confirm, rc, out), Response::RespOk);
        game->setActivePhase(6);
        if (blocker) {
            Command_DeclareBlocker block;
            block.set_card_id(blocker->getId());
            block.set_attacker_player_id(players[0]->getPlayerId());
            block.set_attacker_card_id(attackers.first()->getId());
            EXPECT_EQ(players[1]->cmdDeclareBlocker(block, rc, out), Response::RespOk);
        }
        confirm.set_step(Command_ConfirmCombat::BLOCKERS);
        EXPECT_EQ(players[1]->cmdConfirmCombat(confirm, rc, out), Response::RespOk);
        Command_DealCombatDamage deal;
        return players[0]->cmdDealCombatDamage(deal, rc, out);
    }

    static QString noticeText(const GameEventStorage &ges)
    {
        for (const auto *gec : ges.getGameEventList()) {
            const GameEvent &event = gec->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }
};

// Swans of Bryn Argoll shape: damage to the creature is prevented and its source's controller draws that many.
TEST_F(T8482DamageToACreatureReplacedByOtherTest, DamageToACreatureIsReplacedByADrawAndUndoes)
{
    startGame();
    Server_Card *swans = put(players[1], "Test Swans");
    ASSERT_NE(swans, nullptr);
    const int hand0 = size(players[0], ZoneNames::HAND);
    GameEventStorage ges;
    ASSERT_EQ(cast(players[0], "Test Bolt", swans, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(swans->getDamage(), 0);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), hand0 + 3);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), hand0);
}

// Wolverine, Fierce Fighter shape: the new damage is still dealt, but the damage already on it is healed.
TEST_F(T8482DamageToACreatureReplacedByOtherTest, HealingDealsTheNewDamageButHealsTheOldAndUndoes)
{
    startGame();
    Server_Card *healer = put(players[1], "Test Healer");
    ASSERT_NE(healer, nullptr);
    GameEventStorage first;
    ASSERT_EQ(cast(players[0], "Test Bolt", healer, first), Response::RespOk) << noticeText(first).toStdString();
    ASSERT_EQ(healer->getDamage(), 3);
    GameEventStorage second;
    ASSERT_EQ(cast(players[0], "Test Bolt", healer, second), Response::RespOk) << noticeText(second).toStdString();
    EXPECT_EQ(healer->getDamage(), 3); // the first 3 healed, the second 3 dealt
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(healer->getDamage(), 3);
}

// Weeping Angel shape: damage to another creature is prevented and it is shuffled into its owner's library.
TEST_F(T8482DamageToACreatureReplacedByOtherTest, DamageToACreatureIsShuffledAwayAndUndoes)
{
    startGame();
    ASSERT_NE(put(players[1], "Test Shuffler"), nullptr);
    Server_Card *bear = put(players[1], "Test Bear");
    ASSERT_NE(bear, nullptr);
    const int deck = size(players[1], ZoneNames::DECK);
    GameEventStorage ges;
    ASSERT_EQ(cast(players[0], "Test Bolt", bear, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(size(players[1], ZoneNames::TABLE), 1); // only the shuffler is left
    EXPECT_EQ(size(players[1], ZoneNames::DECK), deck + 1);
    EXPECT_EQ(bear->getDamage(), 0);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(size(players[1], ZoneNames::DECK), deck);
    EXPECT_EQ(size(players[1], ZoneNames::TABLE), 2);
}

// CR 616.1: the damaged player orders two replacements, so the server leaves the damage alone.
TEST_F(T8482DamageToACreatureReplacedByOtherTest, TwoReplacingEffectsAtOnceAreRefusedAndChangeNothing)
{
    startGame();
    ASSERT_NE(put(players[1], "Test Shuffler"), nullptr);
    ASSERT_NE(put(players[1], "Test Shuffler"), nullptr);
    Server_Card *bear = put(players[1], "Test Bear");
    ASSERT_NE(bear, nullptr);
    const int deck = size(players[1], ZoneNames::DECK);
    GameEventStorage ges;
    cast(players[0], "Test Bolt", bear, ges);
    EXPECT_NE(noticeText(ges).indexOf(QStringLiteral("several")), -1) << noticeText(ges).toStdString();
    EXPECT_EQ(bear->getDamage(), 0);
    EXPECT_EQ(size(players[1], ZoneNames::DECK), deck);
}

// Damage that can't be prevented is dealt and the preventing body does nothing.
TEST_F(T8482DamageToACreatureReplacedByOtherTest, UnpreventableDamageIsDealtAndNoCardsAreDrawn)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Torment"), nullptr);
    Server_Card *swans = put(players[1], "Test Swans");
    ASSERT_NE(swans, nullptr);
    typePt(swans, "4/5"); // survives the 3 damage
    const int hand0 = size(players[0], ZoneNames::HAND);
    GameEventStorage ges;
    ASSERT_EQ(cast(players[0], "Test Bolt", swans, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_TRUE(noticeText(ges).isEmpty()) << noticeText(ges).toStdString();
    EXPECT_EQ(swans->getDamage(), 3);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), hand0);
}

// With automation off the server does not resolve the damage effect: nothing changes.
TEST_F(T8482DamageToACreatureReplacedByOtherTest, AutomationOffRefusesToResolveIt)
{
    startGame(false, false);
    Server_Card *swans = put(players[1], "Test Swans");
    ASSERT_NE(swans, nullptr);
    GameEventStorage ges;
    EXPECT_NE(cast(players[0], "Test Bolt", swans, ges), Response::RespOk);
    EXPECT_EQ(swans->getDamage(), 0);
}

// The same body replaces combat damage to the creature.
TEST_F(T8482DamageToACreatureReplacedByOtherTest, CombatDamageToACreatureIsReplacedByADrawAndUndoes)
{
    startGame();
    Server_Card *swans = put(players[1], "Test Swans");
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_NE(swans, nullptr);
    ASSERT_NE(bear, nullptr);
    typePt(swans, "4/3");
    typePt(bear, "2/5"); // survives the swans' own damage
    const int hand0 = size(players[0], ZoneNames::HAND);
    GameEventStorage ges;
    ASSERT_EQ(fight({bear}, swans, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(swans->getDamage(), 0);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), hand0 + 2);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), hand0);
}

// Weeping Angel shape in combat: the creature the angel damages is shuffled into its owner's library.
TEST_F(T8482DamageToACreatureReplacedByOtherTest, CombatDamageToACreatureIsShuffledAway)
{
    startGame();
    Server_Card *shuffler = put(players[1], "Test Shuffler");
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_NE(shuffler, nullptr);
    ASSERT_NE(bear, nullptr);
    typePt(shuffler, "2/6"); // survives the bear's damage
    typePt(bear, "2/2");
    const int deck0 = size(players[0], ZoneNames::DECK);
    GameEventStorage ges;
    ASSERT_EQ(fight({bear}, shuffler, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(size(players[0], ZoneNames::DECK), deck0 + 1);
    EXPECT_EQ(bear->getDamage(), 0);
    // CR 510.2: the shuffler's damage moved the bear away, but the bear's combat damage is dealt all the same.
    EXPECT_EQ(shuffler->getDamage(), 2);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk) << noticeText(undone).toStdString();
    EXPECT_EQ(size(players[0], ZoneNames::DECK), deck0);
    EXPECT_EQ(size(players[0], ZoneNames::TABLE), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().first()->getName(), "Test Bear");
    EXPECT_EQ(shuffler->getDamage(), 0);
}

// CR 615.12: combat damage that can't be prevented is dealt, so the creature's own "is dealt damage" trigger is offered
// before the rest of the body shuffles it away. Undo takes back both.
TEST_F(T8482DamageToACreatureReplacedByOtherTest, UnpreventableCombatDamageTriggersBeforeTheShuffleAndUndoes)
{
    startGame();
    ASSERT_NE(put(players[1], "Test Torment"), nullptr);
    Server_Card *shuffler = put(players[1], "Test Shuffler");
    Server_Card *dog = put(players[0], "Test Dog");
    ASSERT_NE(shuffler, nullptr);
    ASSERT_NE(dog, nullptr);
    typePt(shuffler, "2/6");
    typePt(dog, "2/2"); // the damage is lethal, but the dog is in the library before it could die
    const int deck0 = size(players[0], ZoneNames::DECK);
    GameEventStorage ges;
    ASSERT_EQ(fight({dog}, shuffler, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(size(players[0], ZoneNames::STACK), 1) << "the dog's trigger";
    EXPECT_EQ(size(players[0], ZoneNames::TABLE), 0);
    EXPECT_EQ(size(players[0], ZoneNames::DECK), deck0 + 1);
    EXPECT_EQ(size(players[0], ZoneNames::GRAVE), 0);
    EXPECT_EQ(shuffler->getDamage(), 2);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk) << noticeText(undone).toStdString();
    EXPECT_EQ(size(players[0], ZoneNames::STACK), 0);
    EXPECT_EQ(size(players[0], ZoneNames::TABLE), 1);
    EXPECT_EQ(size(players[0], ZoneNames::DECK), deck0);
    EXPECT_EQ(shuffler->getDamage(), 0);
}

// CR 616.1 + 615.12: unpreventable combat damage still runs the shuffle, but another effect that changes the same
// damage needs the player's order, so the server refuses and moves nothing.
TEST_F(T8482DamageToACreatureReplacedByOtherTest, UnpreventableCombatDamageWithAnotherReplacementIsRefused)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Torment"), nullptr);
    ASSERT_NE(put(players[1], "Test Doubler"), nullptr);
    Server_Card *shuffler = put(players[1], "Test Shuffler");
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_NE(shuffler, nullptr);
    ASSERT_NE(bear, nullptr);
    typePt(shuffler, "2/6");
    typePt(bear, "2/2");
    const int deck0 = size(players[0], ZoneNames::DECK);
    GameEventStorage ges;
    fight({bear}, shuffler, ges);
    EXPECT_NE(noticeText(ges).indexOf(QStringLiteral("another effect")), -1) << noticeText(ges).toStdString();
    EXPECT_EQ(size(players[0], ZoneNames::DECK), deck0);
}

// Wolverine, Fierce Fighter shape in combat: the damage already on the blocker is healed, the new damage is dealt.
TEST_F(T8482DamageToACreatureReplacedByOtherTest, CombatHealingHealsTheOldDamageAndDealsTheNew)
{
    startGame();
    Server_Card *healer = put(players[1], "Test Healer");
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_NE(healer, nullptr);
    ASSERT_NE(bear, nullptr);
    typePt(healer, "2/10");
    typePt(bear, "2/5");
    GameEventStorage first;
    ASSERT_EQ(cast(players[0], "Test Bolt", healer, first), Response::RespOk) << noticeText(first).toStdString();
    ASSERT_EQ(healer->getDamage(), 3);
    GameEventStorage ges;
    ASSERT_EQ(fight({bear}, healer, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(healer->getDamage(), 2); // the first 3 healed, then the bear's 2
}

} // namespace
