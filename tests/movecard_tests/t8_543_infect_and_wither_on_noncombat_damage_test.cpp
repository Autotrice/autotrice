/** @file t8_543_infect_and_wither_on_noncombat_damage_test.cpp
 *  @brief T8-543: noncombat damage from a source with Infect or Wither. Infect deals damage to a creature as
 *         -1/-1 counters and to a player as poison counters (CR 120.3a, 120.3d); Wither deals damage to a
 *         creature as -1/-1 counters and leaves a player's damage alone (CR 120.3h). Covers DealDamage and
 *         EachDamage, and that Deathtouch and Lifelink apply to the same noncombat damage. Made-up cards.
 *  @ingroup Tests
 */

#include "game/game_config.h"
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
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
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

/// A server with a card script library, as Servatrice has when game/forge_cardsfolder is set.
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:3/3\n"},
    {"ram", "Name:Test Ram\nManaCost:1 R\nTypes:Creature Goblin\nPT:3/3\nK:Wither\n"},
    {"elf", "Name:Test Elf\nManaCost:G\nTypes:Creature Elf\nPT:1/1\nK:Infect\n"},
    {"blast", "Name:Test Blast\nManaCost:R\nTypes:Sorcery\nK:Wither\n"
              "A:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3\n"},
    {"spray", "Name:Test Spray\nManaCost:B\nTypes:Instant\nK:Infect\n"
              "A:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 2\n"},
    {"venom", "Name:Test Venom\nManaCost:1 B\nTypes:Instant\nK:Wither\nK:Deathtouch\n"
              "A:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 2\n"},
    {"asp", "Name:Test Asp\nManaCost:B\nTypes:Creature Snake\nPT:1/1\nK:Deathtouch\n"},
    {"swarm", "Name:Test Swarm\nManaCost:2 R\nTypes:Sorcery\n"
              "A:SP$ EachDamage | ValidCards$ Creature.YouCtrl | NumDmg$ 1 | ValidTgts$ Creature\n"},
    {"plague", "Name:Test Plague\nManaCost:2 B\nTypes:Sorcery\n"
               "A:SP$ EachDamage | DefinedDamagers$ Valid Creature.YouCtrl | NumDmg$ 1 | ValidTgts$ Player\n"},
    {"doubler", "Name:Test Doubler\nManaCost:2 G\nTypes:Enchantment\n"
                "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ Permanent.YouCtrl | "
                "ValidCounterType$ M1M1 | ReplaceWith$ DoubleCounters | Description$ twice\n"
                "SVar:DoubleCounters:DB$ ReplaceCounter | ValidCounterType$ M1M1 | Amount$ X\n"
                "SVar:X:ReplaceCount$CounterNum/Twice\n"},
    {"guard", "Name:Test Guard\nManaCost:2 W\nTypes:Creature Human\nPT:2/6\n"
              "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | ReplaceWith$ DmgSelf | "
              "DamageTarget$ Self\n"
              "SVar:DmgSelf:DB$ ReplaceEffect | VarName$ Affected | VarValue$ Self | VarType$ Card\n"},
    {"mirrorwall", "Name:Test Mirrorwall\nManaCost:2\nTypes:Artifact\n"
                   "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | ReplaceWith$ Redir | "
                   "Description$ redirect it\n"
                   "SVar:Redir:DB$ ReplaceEffect | VarName$ Affected | VarValue$ ReplacedSourceController | "
                   "VarType$ Player\n"},
    // #2992: counter lines the server can't apply. The first is Melira, the Living Cure's.
    {"cure", "Name:Test Cure\nManaCost:G W\nTypes:Creature Human\nPT:3/3\n"
             "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidPlayer$ You | ValidCounterType$ POISON | "
             "ReplaceWith$ OnlyOnePoison | Description$ only one\n"
             "SVar:OnlyOnePoison:DB$ ReplaceCounter | ValidCounterType$ POISON | Amount$ 1 | "
             "SubAbility$ DBImmediateTrigger\n"
             "SVar:DBImmediateTrigger:DB$ ImmediateTrigger | Static$ True | Execute$ TrigEffect | "
             "AfterReplacement$ True\n"
             "SVar:TrigEffect:DB$ Effect | StaticAbilities$ NoMorePoison\n"
             "SVar:NoMorePoison:Mode$ CantPutCounter | ValidPlayer$ You | CounterType$ POISON\n"},
    {"balm", "Name:Test Balm\nManaCost:1 W\nTypes:Enchantment\n"
             "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ Permanent.YouCtrl | ValidCounterType$ M1M1 | "
             "ReplaceWith$ OnlyOne | Description$ only one\n"
             "SVar:OnlyOne:DB$ ReplaceCounter | ValidCounterType$ M1M1 | Amount$ 1\n"},
    {"shell", "Name:Test Shell\nManaCost:1 W\nTypes:Creature Turtle\nPT:3/6\n"
              "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ Card.Self | ValidCounterType$ M1M1 | "
              "ReplaceWith$ OnlyOne | Description$ only one\n"
              "SVar:OnlyOne:DB$ ReplaceCounter | ValidCounterType$ M1M1 | Amount$ 1\n"},
    {"reflector", "Name:Test Reflector\nManaCost:1 R\nTypes:Enchantment\n"
                  "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | ReplaceWith$ Back | "
                  "PreventionEffect$ True | AlwaysReplace$ True\n"
                  "SVar:Back:DB$ DealDamage | Defined$ ReplacedSourceController | NumDmg$ X\n"
                  "SVar:X:ReplaceCount$DamageAmount\n"},
    {"martyrdom", "Name:Test Martyrdom\nManaCost:2 W\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
                  "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | ReplaceWith$ DmgEnchanted | "
                  "DamageTarget$ Enchanted\n"
                  "SVar:DmgEnchanted:DB$ ReplaceEffect | VarName$ Affected | VarValue$ Enchanted | VarType$ Card\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Ram", "Test Elf", "Test Blast", "Test Spray", "Test Venom", "Test Asp",
                             "Test Swarm", "Test Plague", "Test Doubler", "Test Guard", "Test Mirrorwall", "Test Cure",
                             "Test Balm", "Test Shell", "Test Reflector", "Test Martyrdom"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8_543Test : public ::testing::Test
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
        keepAllOpeningHands(game);
        ASSERT_EQ(game->getActivePlayer(), 0);
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to @p to, with the P/T the test needs (the server
    /// only knows P/T from the client's card database).
    static Server_Card *
    put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE, const QString &pt = QString())
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() != name) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(QString::fromLatin1(from) == QLatin1String(ZoneNames::DECK) ? i : cards[i]->getId());
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *moved : zone(player, to)->getCards()) {
                    if (!before.contains(moved)) {
                        if (!pt.isEmpty()) {
                            moved->setPT(pt);
                        }
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static int countersOf(const Server_Card *card, const char *kind)
    {
        return card->getCounter(card->counterIdForType(QString::fromLatin1(kind)));
    }

    static int countNamed(Server_Player *player, const char *zoneName, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : zone(player, zoneName)->getCards()) {
            if (card->getName() == name) {
                ++n;
            }
        }
        return n;
    }

    static int poisonOf(Server_Player *player)
    {
        const Server_Counter *counter = player->getCounters().value(player->getPoisonCounterId(), nullptr);
        return counter ? counter->getCount() : 0;
    }

    /// Casts @p name on player 0's stack with one arrow to @p target.
    Server_Card *cast(const QString &name, Server_ArrowTarget *target)
    {
        Server_Card *spell = put(players[0], name, ZoneNames::STACK);
        EXPECT_NE(spell, nullptr);
        if (!spell) {
            return nullptr;
        }
        Command_CreateArrow cmd;
        cmd.set_start_player_id(players[0]->getPlayerId());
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
        EXPECT_EQ(players[0]->cmdCreateArrow(cmd, rc, ges), Response::RespOk);
        return spell;
    }

    Response::ResponseCode resolve(Server_Card *spell, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(spell->getId());
        ResponseContainer rc(0);
        return players[0]->cmdResolveCard(cmd, rc, ges);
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

    Response::ResponseCode undoResolve()
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return players[0]->cmdUndoResolve(cmd, rc, ges);
    }

    /// Resolves the spell cast at @p target and returns the refusal (empty when automated).
    QString castAndResolve(const QString &name, Server_ArrowTarget *target)
    {
        Server_Card *spell = cast(name, target);
        if (!spell) {
            return QStringLiteral("no spell");
        }
        GameEventStorage ges;
        (void)resolve(spell, ges); // a refused resolve answers RespContextError; refusalOf names the reason
        return refusalOf(ges);
    }

    /// #2992: @p name cast at @p target is left to the players because of @p replacer, and changes nothing.
    void expectLeftToThePlayers(const QString &name, Server_ArrowTarget *target, const char *replacer)
    {
        const QString refusal = castAndResolve(name, target);
        EXPECT_TRUE(refusal.contains(QString::fromLatin1(replacer)) && refusal.contains("how counters are put"))
            << refusal.toStdString();
        for (Server_Player *player : players) {
            EXPECT_EQ(player->getLifeTotal(), 40);
            EXPECT_EQ(poisonOf(player), 0);
            for (const Server_Card *card : zone(player, ZoneNames::TABLE)->getCards()) {
                EXPECT_EQ(countersOf(card, "M1M1"), 0) << card->getName().toStdString();
                EXPECT_EQ(card->getDamage(), 0) << card->getName().toStdString();
            }
        }
    }
};

TEST_F(T8_543Test, WitherSpellToACreatureIsMinusCounters)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE, "3/3");
    ASSERT_NE(bear, nullptr);
    EXPECT_EQ(castAndResolve("Test Blast", bear), QString());
    EXPECT_EQ(countersOf(bear, "M1M1"), 3);
    EXPECT_EQ(bear->getDamage(), 0) << "wither damage is not marked as damage";

    ASSERT_EQ(undoResolve(), Response::RespOk);
    EXPECT_EQ(countersOf(bear, "M1M1"), 0);
}

TEST_F(T8_543Test, WitherSpellToAPlayerIsOrdinaryDamage)
{
    startGame();
    EXPECT_EQ(castAndResolve("Test Blast", players[1]), QString());
    EXPECT_EQ(players[1]->getLifeTotal(), 37) << "Wither doesn't change damage to a player";
    EXPECT_EQ(poisonOf(players[1]), 0);
}

TEST_F(T8_543Test, InfectSpellToAPlayerIsPoison)
{
    startGame();
    EXPECT_EQ(castAndResolve("Test Spray", players[1]), QString());
    EXPECT_EQ(poisonOf(players[1]), 2);
    EXPECT_EQ(players[1]->getLifeTotal(), 40) << "infect damage to a player doesn't cost life";

    ASSERT_EQ(undoResolve(), Response::RespOk);
    EXPECT_EQ(poisonOf(players[1]), 0);
}

TEST_F(T8_543Test, InfectSpellToACreatureIsMinusCounters)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE, "3/3");
    ASSERT_NE(bear, nullptr);
    EXPECT_EQ(castAndResolve("Test Spray", bear), QString());
    EXPECT_EQ(countersOf(bear, "M1M1"), 2);
    EXPECT_EQ(bear->getDamage(), 0);
}

TEST_F(T8_543Test, CounterReplacementsApplyToKeywordDamage)
{
    startGame();
    put(players[1], "Test Doubler"); // doubles -1/-1 counters put on its controller's permanents
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE, "3/3");
    ASSERT_NE(bear, nullptr);
    EXPECT_EQ(castAndResolve("Test Blast", bear), QString());
    EXPECT_EQ(countersOf(bear, "M1M1"), 6) << "the AddCounter replacement doubled the three counters";
}

TEST_F(T8_543Test, DeathtouchAndWitherDamageIsLethal)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE, "3/3");
    ASSERT_NE(bear, nullptr);
    EXPECT_EQ(castAndResolve("Test Venom", bear), QString());
    EXPECT_NE(zone(players[1], ZoneNames::GRAVE)->getCard(bear->getId()), nullptr)
        << "any nonzero deathtouch damage to a creature is lethal";
    ASSERT_EQ(undoResolve(), Response::RespOk);
    EXPECT_NE(zone(players[1], ZoneNames::TABLE)->getCard(bear->getId()), nullptr);
    EXPECT_EQ(countersOf(bear, "M1M1"), 0);
}

TEST_F(T8_543Test, EachDamageFromADeathtouchCreatureIsLethal)
{
    startGame();
    put(players[0], "Test Asp", ZoneNames::TABLE, "1/1");
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE, "3/3");
    ASSERT_NE(bear, nullptr);
    EXPECT_EQ(castAndResolve("Test Swarm", bear), QString());
    EXPECT_NE(zone(players[1], ZoneNames::GRAVE)->getCard(bear->getId()), nullptr);
}

TEST_F(T8_543Test, DeathtouchWithWitherIsLethalButPutsCounters)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE, "3/3");
    ASSERT_NE(bear, nullptr);
    EXPECT_EQ(castAndResolve("Test Venom", bear), QString());
    EXPECT_EQ(bear->getDamage(), 0);
    EXPECT_EQ(countNamed(players[1], ZoneNames::TABLE, "Test Bear"), 0);
    EXPECT_EQ(countNamed(players[1], ZoneNames::GRAVE, "Test Bear"), 1);
}

TEST_F(T8_543Test, EachDamageFromAnInfectCreatureToACreatureIsMinusCounters)
{
    startGame();
    put(players[0], "Test Elf", ZoneNames::TABLE, "1/1");
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE, "3/3");
    ASSERT_NE(bear, nullptr);
    EXPECT_EQ(castAndResolve("Test Swarm", bear), QString());
    EXPECT_EQ(countersOf(bear, "M1M1"), 1);
    EXPECT_EQ(bear->getDamage(), 0);

    ASSERT_EQ(undoResolve(), Response::RespOk);
    EXPECT_EQ(countersOf(bear, "M1M1"), 0);
}

TEST_F(T8_543Test, EachDamageFromAnInfectCreatureToAPlayerIsPoison)
{
    startGame();
    put(players[0], "Test Elf", ZoneNames::TABLE, "1/1");
    EXPECT_EQ(castAndResolve("Test Plague", players[1]), QString());
    EXPECT_EQ(poisonOf(players[1]), 1);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
}

TEST_F(T8_543Test, EachDamageFromAWitherCreatureToAPlayerIsOrdinaryDamage)
{
    startGame();
    put(players[0], "Test Ram", ZoneNames::TABLE, "3/3");
    EXPECT_EQ(castAndResolve("Test Plague", players[1]), QString());
    EXPECT_EQ(players[1]->getLifeTotal(), 39);
    EXPECT_EQ(poisonOf(players[1]), 0);
}

TEST_F(T8_543Test, RedirectedWitherDamageToACreatureIsMinusCounters)
{
    startGame();
    Server_Card *guard = put(players[1], "Test Guard", ZoneNames::TABLE, "2/6");
    ASSERT_NE(guard, nullptr);
    EXPECT_EQ(castAndResolve("Test Blast", players[1]), QString());
    EXPECT_EQ(countersOf(guard, "M1M1"), 3);
    EXPECT_EQ(guard->getDamage(), 0);
    EXPECT_EQ(players[1]->getLifeTotal(), 40) << "the damage went to the guard instead";
}

TEST_F(T8_543Test, RedirectedInfectDamageToAPlayerIsPoison)
{
    startGame();
    put(players[1], "Test Mirrorwall");
    EXPECT_EQ(castAndResolve("Test Spray", players[1]), QString());
    EXPECT_EQ(poisonOf(players[0]), 2) << "the redirect sent the infect damage to the source's controller";
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
}

TEST_F(T8_543Test, InfectSpellToAPlayerWithAnUnreadCounterLineIsLeftToThePlayers)
{
    startGame();
    put(players[1], "Test Cure", ZoneNames::TABLE, "3/3");
    expectLeftToThePlayers("Test Spray", players[1], "Test Cure");
}

TEST_F(T8_543Test, WitherSpellToAPlayerIgnoresCounterLines)
{
    startGame();
    put(players[1], "Test Cure", ZoneNames::TABLE, "3/3");
    EXPECT_EQ(castAndResolve("Test Blast", players[1]), QString()) << "no counters are put";
    EXPECT_EQ(players[1]->getLifeTotal(), 37);
}

TEST_F(T8_543Test, WitherSpellToACreatureWithItsOwnUnreadCounterLineIsLeftToThePlayers)
{
    startGame();
    Server_Card *shell = put(players[1], "Test Shell", ZoneNames::TABLE, "3/6");
    ASSERT_NE(shell, nullptr);
    expectLeftToThePlayers("Test Blast", shell, "Test Shell");
}

TEST_F(T8_543Test, EachDamageToAPlayerWithAnUnreadCounterLineIsLeftToThePlayers)
{
    startGame();
    put(players[0], "Test Elf", ZoneNames::TABLE, "1/1");
    put(players[0], "Test Bear", ZoneNames::TABLE, "3/3"); // its ordinary damage is not dealt alone
    put(players[1], "Test Cure", ZoneNames::TABLE, "3/3");
    expectLeftToThePlayers("Test Plague", players[1], "Test Cure");
}

TEST_F(T8_543Test, EachDamageToACreatureWithAnUnreadCounterLineIsLeftToThePlayers)
{
    startGame();
    put(players[0], "Test Elf", ZoneNames::TABLE, "1/1");
    put(players[1], "Test Balm");
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE, "3/3");
    ASSERT_NE(bear, nullptr);
    expectLeftToThePlayers("Test Swarm", bear, "Test Balm");
}

TEST_F(T8_543Test, RedirectedWitherDamageWithAnUnreadCounterLineIsLeftToThePlayers)
{
    startGame();
    put(players[1], "Test Guard", ZoneNames::TABLE, "2/6");
    put(players[1], "Test Balm");
    expectLeftToThePlayers("Test Blast", players[1], "Test Balm");
}

TEST_F(T8_543Test, WitherDamageRedirectedByAnAuraWithAnUnreadCounterLineIsLeftToThePlayers)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE, "3/3");
    Server_Card *aura = put(players[1], "Test Martyrdom");
    ASSERT_TRUE(bear && aura);
    aura->setParentCard(bear);
    put(players[1], "Test Balm");
    expectLeftToThePlayers("Test Blast", players[1], "Test Balm");
}

TEST_F(T8_543Test, RedirectedInfectDamageWithAnUnreadCounterLineIsLeftToThePlayers)
{
    startGame();
    put(players[1], "Test Mirrorwall");
    put(players[0], "Test Cure", ZoneNames::TABLE, "3/3");
    expectLeftToThePlayers("Test Spray", players[1], "Test Cure");
}

TEST_F(T8_543Test, ReflectedInfectDamageWithAnUnreadCounterLineIsLeftToThePlayers)
{
    startGame();
    put(players[1], "Test Reflector");
    put(players[0], "Test Cure", ZoneNames::TABLE, "3/3");
    expectLeftToThePlayers("Test Spray", players[1], "Test Cure");
}

} // namespace
