/** @file t8_298_dealdamage_rememberamount_server_test.cpp
 *  @brief t8-298 p3: DealDamage RememberAmount$ remembers the damage really dealt (prevented damage counts 0), and a
 *         redirect body that replaces the damage refuses the link. Made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/effect_support.h"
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
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/replacement_spec.h>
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
    {"sucker",
     "Name:Test Sucker\nManaCost:2 B\nTypes:Creature Vampire\nPT:1/1\n"
     "A:AB$ DealDamage | Cost$ T | Defined$ Player.Opponent | NumDmg$ 2 | RememberAmount$ True | SubAbility$ SuckGain\n"
     "SVar:SuckGain:DB$ GainLife | Defined$ You | LifeAmount$ SuckX | SubAbility$ SuckClean\n"
     "SVar:SuckX:Count$RememberedNumber\n"
     "SVar:SuckClean:DB$ Cleanup | ClearRemembered$ True\n"},
    {"ward", "Name:Test Ward\nManaCost:1 W\nTypes:Enchantment\n"
             "R:Event$ DamageDone | ActiveZones$ Battlefield | Prevent$ True | ValidTarget$ You | "
             "Description$ Prevent all damage to you.\n"},
    // Deals 3 to any target and you gain the damage really dealt.
    {"siphon", "Name:Test Siphon\nManaCost:R\nTypes:Instant\n"
               "A:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3 | RememberAmount$ True | SubAbility$ SipGain\n"
               "SVar:SipGain:DB$ GainLife | Defined$ You | LifeAmount$ SipX\nSVar:SipX:Count$RememberedNumber\n"},
    // Once-only Effect: the next instant or sorcery damage to you is dealt to that source's controller instead.
    {"mirror", "Name:Test Mirror\nManaCost:W\nTypes:Instant\n"
               "A:SP$ Effect | Name$ Test Mirror Shield | ReplacementEffects$ RMirror\n"
               "SVar:RMirror:Event$ DamageDone | ValidSource$ Instant,Sorcery | ValidTarget$ You | "
               "ReplaceWith$ Redir | Description$ Redirect it.\n"
               "SVar:Redir:DB$ ReplaceEffect | VarName$ Affected | VarValue$ ReplacedSourceController | "
               "VarType$ Player | SubAbility$ Exile\n"
               "SVar:Exile:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile\n"},
    // Damage to you is replaced by gaining that much life.
    {"gainer", "Name:Test Gainer\nManaCost:1 W\nTypes:Enchantment\n"
               "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | ReplaceWith$ Gain | "
               "PreventionEffect$ True\n"
               "SVar:Gain:DB$ GainLife | Defined$ You | LifeAmount$ GainX\nSVar:GainX:ReplaceCount$DamageAmount\n"},
    {"food", "Name:Test Food\nManaCost:1\nTypes:Artifact Food\n"},
    // Giant Opportunity's strict sacrifice: exactly two Foods or none, and you gain 5 only if you paid.
    {"opportunity", "Name:Test Opportunity\nManaCost:2 G\nTypes:Sorcery\n"
                    "A:SP$ Sacrifice | SacValid$ Food | Defined$ You | Amount$ 2 | StrictAmount$ True | "
                    "RememberSacrificed$ True | SubAbility$ OppClean\n"
                    "SVar:OppClean:DB$ Cleanup | ClearRemembered$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Bear", "main");
        deck.addCard("Test Sucker", "main");
        deck.addCard("Test Ward", "main");
        deck.addCard("Test Siphon", "main");
        deck.addCard("Test Mirror", "main");
        deck.addCard("Test Gainer", "main");
        deck.addCard("Test Food", "main");
        deck.addCard("Test Opportunity", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class RememberDamageTest : public ::testing::Test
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
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        server.library.addTokenScript("c_1_1_spirit", "Name:Spirit Token\nManaCost:no cost\nColors:colorless\n"
                                                      "Types:Creature Spirit\nPT:1/1\nOracle:\n");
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

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone = ZoneNames::TABLE)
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

    static void setCounter(Server_Card *card, const char *type, int value)
    {
        (void)card->setCounterByType(QString::fromLatin1(type), value);
    }

    static int counters(const Server_Card *card, const char *type)
    {
        const int id = card->counterIdForType(QString::fromLatin1(type));
        return id < 0 ? 0 : card->getCounter(id);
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

    static int lifeOf(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    /// Casts @p name from @p caster at @p target (null: no arrow) and returns the resolve result.
    Response::ResponseCode
    cast(Server_Player *caster, const char *name, Server_ArrowTarget *target, GameEventStorage &ges)
    {
        Server_Card *spell = put(caster, QString::fromLatin1(name), ZoneNames::STACK);
        EXPECT_NE(spell, nullptr);
        if (!spell) {
            return Response::RespInvalidCommand;
        }
        if (target) {
            EXPECT_EQ(arrow(caster, spell, target), Response::RespOk);
        }
        return resolve(caster, spell, ges);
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

    /// Activates the first ability of @p card, then resolves the ability on the stack.
    void activate(Server_Player *player, Server_Card *card)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(player->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
        const QList<Server_Card *> stack = player->getZones().value(ZoneNames::STACK)->getCards();
        ASSERT_FALSE(stack.isEmpty());
        GameEventStorage resolveGes;
        ASSERT_EQ(resolve(player, stack.last(), resolveGes), Response::RespOk) << refusalOf(resolveGes).toStdString();
    }
};

TEST_F(RememberDamageTest, RemembersTheDamageDealtToEachOpponent)
{
    startGame();
    Server_Card *sucker = put(players[0], "Test Sucker");
    ASSERT_TRUE(sucker);
    const int life = players[0]->getLifeTotal();
    const int b = players[1]->getLifeTotal();
    const int c = players[2]->getLifeTotal();
    activate(players[0], sucker);
    EXPECT_EQ(players[1]->getLifeTotal(), b - 2);
    EXPECT_EQ(players[2]->getLifeTotal(), c - 2);
    EXPECT_EQ(players[0]->getLifeTotal(), life + 4);
}

TEST_F(RememberDamageTest, PreventedDamageIsNotRemembered)
{
    startGame();
    Server_Card *sucker = put(players[0], "Test Sucker");
    ASSERT_TRUE(sucker);
    ASSERT_TRUE(put(players[1], "Test Ward"));
    const int life = players[0]->getLifeTotal();
    const int b = players[1]->getLifeTotal();
    const int c = players[2]->getLifeTotal();
    activate(players[0], sucker);
    EXPECT_EQ(players[1]->getLifeTotal(), b);
    EXPECT_EQ(players[2]->getLifeTotal(), c - 2);
    EXPECT_EQ(players[0]->getLifeTotal(), life + 2);
}

TEST_F(RememberDamageTest, DamageRedirectedOntoAPlayerIsRemembered)
{
    startGame();
    GameEventStorage mirror;
    ASSERT_EQ(cast(players[1], "Test Mirror", nullptr, mirror), Response::RespOk);
    const int caster = lifeOf(players[0]);
    const int shielded = lifeOf(players[1]);
    GameEventStorage ges;
    ASSERT_EQ(cast(players[0], "Test Siphon", players[1], ges), Response::RespOk) << refusalOf(ges).toStdString();
    // The 3 damage went to the caster instead (applyPlayerDamage counts it as dealt), so they gain the 3 back.
    EXPECT_EQ(lifeOf(players[1]), shielded);
    EXPECT_EQ(lifeOf(players[0]), caster - 3 + 3);
}

TEST_F(RememberDamageTest, DamageBodyThatReplacesTheDamageRefusesToResolveByHand)
{
    startGame();
    ASSERT_TRUE(put(players[1], "Test Gainer"));
    const int caster = lifeOf(players[0]);
    const int victim = lifeOf(players[1]);
    GameEventStorage ges;
    cast(players[0], "Test Siphon", players[1], ges);
    EXPECT_TRUE(refusalOf(ges).contains("resolve it by hand")) << refusalOf(ges).toStdString();
    EXPECT_EQ(lifeOf(players[1]), victim);
    EXPECT_EQ(lifeOf(players[0]), caster);
}

TEST_F(RememberDamageTest, StrictSacrificeWithTooFewFoodsSacrificesNone)
{
    startGame();
    Server_Card *food = put(players[0], "Test Food");
    ASSERT_TRUE(food);
    GameEventStorage ges;
    ASSERT_EQ(cast(players[0], "Test Opportunity", nullptr, ges), Response::RespOk) << refusalOf(ges).toStdString();
    // Giant Opportunity can't be partly paid: with one Food nothing is sacrificed.
    EXPECT_EQ(food->getZone()->getName(), QString(ZoneNames::TABLE));
}

TEST_F(RememberDamageTest, StrictSacrificeWithTwoFoodsSacrificesBoth)
{
    startGame();
    Server_Card *first = put(players[0], "Test Food");
    Server_Card *second = put(players[0], "Test Food");
    ASSERT_TRUE(first && second);
    GameEventStorage ges;
    ASSERT_EQ(cast(players[0], "Test Opportunity", nullptr, ges), Response::RespOk) << refusalOf(ges).toStdString();
    // Two Foods pay it in full, so both are sacrificed.
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::TABLE)->getCards().size(), 0);
}

} // namespace
