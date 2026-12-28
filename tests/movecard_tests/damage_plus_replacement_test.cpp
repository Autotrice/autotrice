/** @file damage_plus_replacement_test.cpp
 *  @brief DAMAGE-AMOUNT: "plus N" lines (Torbran) and "less than its power becomes its power" (Ojer Axonil) on effect
 *         damage. Real Forge scripts via FORGE_CARDSFOLDER.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/effect_support.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QProcessEnvironment>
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
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng = nullptr; is defined by the server library this test links, so it is not redefined here.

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
    {"anybolt", "Name:Test Any Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 1\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    // S5b: Effect-held DamageDone lines that read the held set in their selectors and bodies.
    {"muzzle", "Name:Test Muzzle\nManaCost:W\nTypes:Instant\nA:SP$ Effect | ValidTgts$ Creature | RememberObjects$ "
               "Targeted | ExileOnMoved$ Battlefield | ReplacementEffects$ Mute\n"
               "SVar:Mute:Event$ DamageDone | Prevent$ True | ValidTarget$ Card.IsRemembered\n"},
    {"lendguard", "Name:Test Lendguard\nManaCost:W\nTypes:Instant\nA:SP$ Effect | ValidTgts$ Player | "
                  "RememberObjects$ Targeted | ReplacementEffects$ RGuard\n"
                  "SVar:RGuard:Event$ DamageDone | Prevent$ True | ValidTarget$ Player.IsRemembered\n"},
    {"sacrifice", "Name:Test Sacrifice\nManaCost:W\nTypes:Instant\nA:SP$ Effect | ValidTgts$ Creature | "
                  "RememberObjects$ Targeted | ReplacementEffects$ DamageEvent\n"
                  "SVar:DamageEvent:Event$ DamageDone | ValidTarget$ You | ReplaceWith$ Sac | DamageTarget$ "
                  "Remembered\n"
                  "SVar:Sac:DB$ ReplaceEffect | VarName$ Affected | VarValue$ Remembered | VarType$ Card\n"},
    {"deflect", "Name:Test Deflect\nManaCost:W\nTypes:Instant\nA:SP$ Effect | ValidTgts$ Player | RememberObjects$ "
                "Targeted | ReplacementEffects$ DamageEvent\n"
                "SVar:DamageEvent:Event$ DamageDone | ValidTarget$ You | ReplaceWith$ Send | DamageTarget$ "
                "Remembered\n"
                "SVar:Send:DB$ ReplaceEffect | VarName$ Affected | VarValue$ Remembered | VarType$ Player\n"},
    // T8-402: Mirror Strike's shape: the remembered creature's damage to you goes to its controller.
    {"mirror", "Name:Test Mirror\nManaCost:W\nTypes:Instant\nA:SP$ Effect | ValidTgts$ Creature | RememberObjects$ "
               "Targeted | ExileOnMoved$ Battlefield | ReplacementEffects$ DamageEvent\n"
               "SVar:DamageEvent:Event$ DamageDone | ValidSource$ Creature.IsRemembered | ValidTarget$ You | "
               "ReplaceWith$ MirrorDmg | DamageTarget$ ReplacedSourceController\n"
               "SVar:MirrorDmg:DB$ ReplaceEffect | VarName$ Affected | VarValue$ ReplacedSourceController | VarType$ "
               "Player\n"},
    // #2292: a card's own DamageDone amount line, active from the command zone (a Vanguard / Plane commander-style
    // card), and the same body restricted to the battlefield.
    {"cmdoubler", "Name:Test Command Doubler\nManaCost:2 R\nTypes:Vanguard\n"
                  "R:Event$ DamageDone | ActiveZones$ Command | ValidSource$ Card,Emblem | ValidTarget$ "
                  "Permanent,Player | ReplaceWith$ CmdDouble\n"
                  "SVar:CmdDouble:DB$ ReplaceEffect | VarName$ DamageAmount | VarValue$ CmdX\n"
                  "SVar:CmdX:ReplaceCount$DamageAmount/Twice\n"},
    {"tabledoubler", "Name:Test Table Doubler\nManaCost:2 R\nTypes:Creature Human\nPT:2/2\n"
                     "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidSource$ Card,Emblem | ValidTarget$ "
                     "Permanent,Player | ReplaceWith$ TableDouble\n"
                     "SVar:TableDouble:DB$ ReplaceEffect | VarName$ DamageAmount | VarValue$ TableX\n"
                     "SVar:TableX:ReplaceCount$DamageAmount/Twice\n"},
    // #2292: an Effect's line with ActiveZones$ Command (Approach My Molten Realm shape).
    {"molten", "Name:Test Molten Realm\nManaCost:R\nTypes:Instant\nA:SP$ Effect | ReplacementEffects$ MoltenRealm | "
               "Duration$ EOT\n"
               "SVar:MoltenRealm:Event$ DamageDone | ActiveZones$ Command | ValidSource$ Card,Emblem | ValidTarget$ "
               "Permanent,Player | ReplaceWith$ EffDouble\n"
               "SVar:EffDouble:DB$ ReplaceEffect | VarName$ DamageAmount | VarValue$ EffX\n"
               "SVar:EffX:ReplaceCount$DamageAmount/Twice\n"},
};

const std::pair<const char *, const char *> kRealCards[] = {
    {"o/ojer_axonil_deepest_might_temple_of_power.txt", "ojeraxonildeepestmight"},
    {"t/torbran_thane_of_red_fell.txt", "torbranthaneofredfell"},
    {"g/guardian_seraph.txt", "guardianseraph"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Muzzle", "Test Lendguard", "Test Sacrifice", "Test Deflect", "Test Mirror",
                             "Test Command Doubler", "Test Table Doubler", "Test Molten Realm"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Any Bolt", "main");
        deck.addCard("Test Bear", "main");
        deck.addCard("Ojer Axonil, Deepest Might", "main");
        deck.addCard("Torbran, Thane of Red Fell", "main");
        deck.addCard("Guardian Seraph", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class DamagePlusTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};
    int realCardsLoaded = 0; ///< real Forge scripts read from FORGE_CARDSFOLDER (Linux CI has none)

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        for (const auto &[file, key] : kRealCards) {
            const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
            QFile f(folder + "/" + file); // the real Forge script, when the cardsfolder is set
            if (!folder.isEmpty() && f.open(QIODevice::ReadOnly)) {
                server.library.addScript(key, QString::fromUtf8(f.readAll()));
                ++realCardsLoaded;
            }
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

    void startGame(bool commander = false)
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

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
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

    static int count(Server_Player *player, const char *zone, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : player->getZones().value(zone)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static bool hasNotice(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == type) {
                return true;
            }
        }
        return false;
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

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static Response::ResponseCode
    declare(Server_Player *player, const Server_Card *card, int defenderPlayer, GameEventStorage &ges)
    {
        Command_DeclareAttacker cmd;
        cmd.set_card_id(card->getId());
        cmd.set_defender_player_id(defenderPlayer);
        cmd.set_defender_card_id(-1);
        ResponseContainer rc(0);
        return player->cmdDeclareAttacker(cmd, rc, ges);
    }

    static Response::ResponseCode confirm(Server_Player *player, GameEventStorage &ges)
    {
        Command_ConfirmCombat cmd;
        cmd.set_step(Command_ConfirmCombat::ATTACKERS);
        ResponseContainer rc(0);
        return player->cmdConfirmCombat(cmd, rc, ges);
    }

    static Response::ResponseCode confirmBlocks(Server_Player *player, GameEventStorage &ges)
    {
        Command_ConfirmCombat cmd;
        cmd.set_step(Command_ConfirmCombat::BLOCKERS);
        ResponseContainer rc(0);
        return player->cmdConfirmCombat(cmd, rc, ges);
    }

    static Response::ResponseCode dealRaw(Server_Player *player, GameEventStorage &ges, ResponseContainer &rc)
    {
        Command_DealCombatDamage cmd;
        return player->cmdDealCombatDamage(cmd, rc, ges);
    }
};

} // namespace

/// Player 0 bolts (1 damage) @p victim with the given permanents out; returns the life @p victim lost.
class DamagePlusBolt : public DamagePlusTest
{
protected:
    int boltLoses(int victim, const QList<std::pair<int, QString>> &permanents, const char *ojerPT = "4/4")
    {
        startGame();
        for (const auto &[seat, name] : permanents) {
            Server_Card *card = put(players[seat], name, ZoneNames::TABLE);
            if (name.startsWith("Ojer")) {
                card->setPT(ojerPT);
            }
        }
        Server_Card *bolt = put(players[0], "Test Any Bolt", ZoneNames::STACK);
        EXPECT_EQ(arrow(players[0], bolt, players[victim]), Response::RespOk);
        GameEventStorage ges;
        EXPECT_EQ(resolve(players[0], bolt, ges), Response::RespOk) << refusalOf(ges).toStdString();
        return 40 - life(players[victim]);
    }
};

#define NEEDS_CARDS()                                                                                                  \
    if (realCardsLoaded < int(std::size(kRealCards))) {                                                                \
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";                                                                   \
    }

TEST_F(DamagePlusBolt, OjerRaisesASmallBoltToHisPowerAndUndoRestores)
{
    NEEDS_CARDS();
    EXPECT_EQ(boltLoses(1, {{0, "Ojer Axonil, Deepest Might"}}), 4);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[1]), 40);
}

TEST_F(DamagePlusBolt, OjerReadsHisCurrentPower)
{
    NEEDS_CARDS();
    EXPECT_EQ(boltLoses(1, {{0, "Ojer Axonil, Deepest Might"}}, "6/6"), 6);
}

TEST_F(DamagePlusBolt, OjerOfAnOpponentDoesNothing)
{
    NEEDS_CARDS();
    EXPECT_EQ(boltLoses(1, {{2, "Ojer Axonil, Deepest Might"}}), 1);
}

TEST_F(DamagePlusBolt, TorbranAddsTwo)
{
    NEEDS_CARDS();
    EXPECT_EQ(boltLoses(1, {{0, "Torbran, Thane of Red Fell"}}), 3);
}

TEST_F(DamagePlusBolt, VictimPicksTheSmallestOrder)
{
    NEEDS_CARDS();
    // Raised to 4 first, then Torbran's +2, is 6; Torbran first gives 3, which is then raised to 4.
    EXPECT_EQ(boltLoses(1, {{0, "Ojer Axonil, Deepest Might"}, {0, "Torbran, Thane of Red Fell"}}), 4);
}

TEST_F(DamagePlusBolt, FullyPreventedDamageIsNotRaised)
{
    NEEDS_CARDS();
    EXPECT_EQ(boltLoses(1, {{0, "Ojer Axonil, Deepest Might"}, {1, "Guardian Seraph"}}), 0);
}

// S5b: an Effect's `ValidTarget$ Card.IsRemembered` line shields only the card it remembers, and the damage undo
// takes the shield's answer back with it.
TEST_F(DamagePlusTest, EffectShieldCoversOnlyTheRememberedCreatureAndUndoes)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *other = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *muzzle = put(players[0], "Test Muzzle", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], muzzle, mine), Response::RespOk);
    GameEventStorage shield;
    ASSERT_EQ(resolve(players[0], muzzle, shield), Response::RespOk) << refusalOf(shield).toStdString();

    Server_Card *bolt = put(players[0], "Test Any Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], bolt, mine), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], bolt, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(mine->getDamage(), 0);

    Server_Card *bolt2 = put(players[0], "Test Any Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], bolt2, other), Response::RespOk);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], bolt2, ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    EXPECT_EQ(other->getDamage(), 1);

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(other->getDamage(), 0);
}

// S5b: `ValidTarget$ Player.IsRemembered` shields the remembered player (the card form above is not a player).
TEST_F(DamagePlusTest, EffectShieldCoversOnlyTheRememberedPlayerAndUndoes)
{
    startGame();
    Server_Card *guard = put(players[0], "Test Lendguard", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], guard, players[1]), Response::RespOk);
    GameEventStorage shield;
    ASSERT_EQ(resolve(players[0], guard, shield), Response::RespOk) << refusalOf(shield).toStdString();

    Server_Card *bolt = put(players[0], "Test Any Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], bolt, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], bolt, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[1]), 40);

    Server_Card *bolt2 = put(players[0], "Test Any Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], bolt2, players[2]), Response::RespOk);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], bolt2, ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    EXPECT_EQ(life(players[2]), 39);

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[2]), 40);
}

// S5b: an Effect's `ReplaceEffect ... VarValue$ Remembered | VarType$ Card` body sends damage to the remembered card,
// and undo gives it back.
TEST_F(DamagePlusTest, EffectRedirectsDamageToTheRememberedCreatureAndUndoes)
{
    startGame();
    Server_Card *remembered = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *sacrifice = put(players[0], "Test Sacrifice", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], sacrifice, remembered), Response::RespOk);
    GameEventStorage route;
    ASSERT_EQ(resolve(players[0], sacrifice, route), Response::RespOk) << refusalOf(route).toStdString();

    Server_Card *bolt = put(players[0], "Test Any Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], bolt, players[0]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], bolt, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[0]), 40);
    EXPECT_EQ(remembered->getDamage(), 1);

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(remembered->getDamage(), 0);
}

// S5b: the same body with `VarType$ Player` sends the damage to the remembered player.
TEST_F(DamagePlusTest, EffectRedirectsDamageToTheRememberedPlayerAndUndoes)
{
    startGame();
    Server_Card *deflect = put(players[0], "Test Deflect", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], deflect, players[1]), Response::RespOk);
    GameEventStorage route;
    ASSERT_EQ(resolve(players[0], deflect, route), Response::RespOk) << refusalOf(route).toStdString();

    Server_Card *bolt = put(players[0], "Test Any Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], bolt, players[0]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], bolt, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[0]), 40);
    EXPECT_EQ(life(players[1]), 39);

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[1]), 40);
}

// S5b: combat damage to the Effect's controller is sent to the remembered creature, which dies of it like any other
// creature in that combat; undo brings it back undamaged.
TEST_F(DamagePlusTest, CombatDamageIsRedirectedToTheRememberedCreatureAndUndoes)
{
    startGame();
    Server_Card *remembered = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *attacker = put(players[1], "Test Bear", ZoneNames::TABLE);
    attacker->setPT("2/2");
    game->setActivePlayer(1);
    game->setActivePhase(5); // declare attackers
    GameEventStorage attackers;
    ASSERT_EQ(declare(players[1], attacker, 0, attackers), Response::RespOk);
    ASSERT_EQ(confirm(players[1], attackers), Response::RespOk);
    game->setActivePhase(6); // declare blockers
    GameEventStorage blockers;
    ASSERT_EQ(confirmBlocks(players[0], blockers), Response::RespOk);

    // The shield is made during combat: an end-of-turn Effect would have lapsed when the turn changed above.
    Server_Card *sacrifice = put(players[0], "Test Sacrifice", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], sacrifice, remembered), Response::RespOk);
    GameEventStorage route;
    ASSERT_EQ(resolve(players[0], sacrifice, route), Response::RespOk) << refusalOf(route).toStdString();

    GameEventStorage ges;
    ResponseContainer rc(0);
    ASSERT_EQ(dealRaw(players[1], ges, rc), Response::RespOk);
    EXPECT_EQ(life(players[0]), 40);
    const auto cardsIn = [this](const char *zone) { return players[0]->getZones().value(zone)->getCards(); };
    EXPECT_TRUE(cardsIn(ZoneNames::TABLE).isEmpty());
    EXPECT_TRUE(cardsIn(ZoneNames::GRAVE).contains(remembered));

    ASSERT_EQ(undoResolve(players[1]), Response::RespOk);
    EXPECT_FALSE(cardsIn(ZoneNames::GRAVE).contains(remembered));
    ASSERT_EQ(cardsIn(ZoneNames::TABLE).size(), 1);
    EXPECT_EQ(cardsIn(ZoneNames::TABLE).first()->getName(), "Test Bear");
    EXPECT_EQ(cardsIn(ZoneNames::TABLE).first()->getDamage(), 0);
}

// T8-402: an Effect's redirect to the damage source's controller (Mirror Strike) sends the remembered creature's
// combat damage to its controller instead of to the Effect's controller, and undo gives the life back.
TEST_F(DamagePlusTest, EffectRedirectsRememberedSourceDamageToItsControllerAndUndoes)
{
    startGame();
    Server_Card *attacker = put(players[1], "Test Bear", ZoneNames::TABLE);
    attacker->setPT("2/2");
    game->setActivePlayer(1);
    game->setActivePhase(5); // declare attackers
    GameEventStorage attackers;
    ASSERT_EQ(declare(players[1], attacker, 0, attackers), Response::RespOk);
    ASSERT_EQ(confirm(players[1], attackers), Response::RespOk);
    game->setActivePhase(6); // declare blockers
    GameEventStorage blockers;
    ASSERT_EQ(confirmBlocks(players[0], blockers), Response::RespOk);

    // The shield is made during combat: an end-of-turn Effect would have lapsed when the turn changed above.
    Server_Card *mirror = put(players[0], "Test Mirror", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], mirror, attacker), Response::RespOk);
    GameEventStorage route;
    ASSERT_EQ(resolve(players[0], mirror, route), Response::RespOk) << refusalOf(route).toStdString();

    GameEventStorage ges;
    ResponseContainer rc(0);
    ASSERT_EQ(dealRaw(players[1], ges, rc), Response::RespOk);
    EXPECT_EQ(life(players[0]), 40);
    EXPECT_EQ(life(players[1]), 38);

    ASSERT_EQ(undoResolve(players[1]), Response::RespOk);
    EXPECT_EQ(life(players[1]), 40);
}

// #2292: a card's own DamageDone amount line is read from the command zone when it says ActiveZones$ Command (a
// Vanguard / Plane card). Exactly one doubling applies, and undo takes it back.
TEST_F(DamagePlusTest, CommandZoneDoublingLineAppliesOnceAndUndoes)
{
    startGame(true);
    ASSERT_NE(put(players[0], "Test Command Doubler", ZoneNames::COMMAND), nullptr);
    Server_Card *bolt = put(players[0], "Test Any Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], bolt, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], bolt, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[1]), 38);

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[1]), 40);
}

// The battlefield-only line keeps applying as before.
TEST_F(DamagePlusTest, BattlefieldDoublingLineStillApplies)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Table Doubler", ZoneNames::TABLE), nullptr);
    Server_Card *bolt = put(players[0], "Test Any Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], bolt, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], bolt, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[1]), 38);
}

// A Battlefield-only line is not active on a card sitting in the command zone.
TEST_F(DamagePlusTest, CommandZoneHolderWithABattlefieldLineDoesNotApply)
{
    startGame(true);
    ASSERT_NE(put(players[0], "Test Table Doubler", ZoneNames::COMMAND), nullptr);
    Server_Card *bolt = put(players[0], "Test Any Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], bolt, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], bolt, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[1]), 39);
}

// An Effect-held line with ActiveZones$ Command applies once too (the emblem-like Command holder).
TEST_F(DamagePlusTest, EffectHeldCommandDoublingLineAppliesOnce)
{
    startGame(true);
    Server_Card *molten = put(players[0], "Test Molten Realm", ZoneNames::STACK);
    GameEventStorage cast;
    ASSERT_EQ(resolve(players[0], molten, cast), Response::RespOk) << refusalOf(cast).toStdString();

    Server_Card *bolt = put(players[0], "Test Any Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], bolt, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], bolt, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[1]), 38);
}
