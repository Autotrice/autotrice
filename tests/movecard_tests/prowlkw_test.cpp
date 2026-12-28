/** @file prowlkw_test.cpp
 *  @brief Prowl keyword: Prowl keyword
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "game/server_trigger_offers.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/valid_selector.h>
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"swamp", "Name:Swamp\nTypes:Basic Land Swamp\n"},
    {"prowler",
     "Name:Test Prowler\nManaCost:3 B\nTypes:Tribal Instant Goblin Rogue\nK:Prowl:B\nA:SP$ Draw | NumCards$ 1\n"},
    {"plain", "Name:Test Plain\nManaCost:3 B\nTypes:Tribal Instant Goblin Rogue\nA:SP$ Draw | NumCards$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Prowler", "main");
    deck.addCard("Test Plain", "main");
    for (int i = 0; i < 28; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ProwlkwTest : public ::testing::Test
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

    /// The card moved to the hand, then onto the stack, so it is cast from the hand.
    static Server_Card *castFromHand(Server_Player *player, const QString &name)
    {
        if (!put(player, name, ZoneNames::HAND)) {
            return nullptr;
        }
        return put(player, name, ZoneNames::STACK);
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

/// A creature with @p types (type-line words) dealt @p dmg combat damage to player @p victim.
void combatDamage(Server_Game *game, int victim, const QStringList &types, bool changeling = false, bool known = true)
{
    TriggerEvent event;
    event.kind = rules::TriggerSpec::Event::DamageDone;
    event.damageToPlayer = true;
    event.damagedPlayerId = victim;
    event.combatDamage = true;
    event.controllerId = 0; // the casting player
    event.eventAmount = 2;
    event.facts.typesKnown = known;
    event.facts.types = types;
    event.facts.changeling = changeling;
    game->noteDamageTally(event);
}

bool payAlt(Server_Player *p, const Server_Card *spell, Response_PayCost *out = nullptr)
{
    Command_PayCost cmd;
    cmd.set_card_id(spell->getId());
    cmd.set_alt_cost(true);
    GameEventStorage ges;
    ResponseContainer rc(0);
    p->cmdPayCost(cmd, rc, ges);
    auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension());
    if (out && re) {
        *out = *re;
    }
    return re && re->paid() && re->alt_cost_paid();
}

void setPool(Server_Player *p, const QString &name, int value)
{
    for (Server_Counter *c : p->getCounters()) {
        if (c->getName() == name) {
            c->setCount(value);
            return;
        }
    }
    ADD_FAILURE() << "no counter " << name.toStdString();
}

TEST_F(ProwlkwTest, ProwlIsCastForTheProwlCostWhenASharedTypeDealtCombatDamage)
{
    startGame();
    Server_Card *spell = castFromHand(players[0], "Test Prowler");
    ASSERT_NE(spell, nullptr);
    combatDamage(game, 1, {"Creature", "Goblin"});
    setPool(players[0], "b", 1);
    EXPECT_TRUE(payAlt(players[0], spell)) << "1 black mana, not the 4 of the mana cost";
}

TEST_F(ProwlkwTest, ProwlIsRefusedWithoutCombatDamage)
{
    startGame();
    Server_Card *spell = castFromHand(players[0], "Test Prowler");
    ASSERT_NE(spell, nullptr);
    setPool(players[0], "b", 1);
    EXPECT_FALSE(payAlt(players[0], spell));
}

TEST_F(ProwlkwTest, ProwlIsRefusedWhenNoTypeIsShared)
{
    startGame();
    Server_Card *spell = castFromHand(players[0], "Test Prowler");
    ASSERT_NE(spell, nullptr);
    combatDamage(game, 1, {"Creature", "Elf"});
    setPool(players[0], "b", 1);
    EXPECT_FALSE(payAlt(players[0], spell));
}

TEST_F(ProwlkwTest, ProwlIgnoresNoncreatureDamageAndCardTypeWords)
{
    startGame();
    Server_Card *spell = castFromHand(players[0], "Test Prowler");
    ASSERT_NE(spell, nullptr);
    combatDamage(game, 1, {"Artifact", "Goblin"}); // not a creature
    combatDamage(game, 1, {"Creature", "Elf"});    // shares only the card type Creature
    setPool(players[0], "b", 1);
    EXPECT_FALSE(payAlt(players[0], spell));
}

TEST_F(ProwlkwTest, ProwlAcceptsAChangelingSource)
{
    startGame();
    Server_Card *spell = castFromHand(players[0], "Test Prowler");
    ASSERT_NE(spell, nullptr);
    combatDamage(game, 2, {"Creature", "Shapeshifter"}, true);
    setPool(players[0], "b", 1);
    EXPECT_TRUE(payAlt(players[0], spell));
}

TEST_F(ProwlkwTest, ProwlWithUnreadableSourceTypesStaysManual)
{
    startGame();
    Server_Card *spell = castFromHand(players[0], "Test Prowler");
    ASSERT_NE(spell, nullptr);
    combatDamage(game, 1, {}, false, false);
    setPool(players[0], "b", 1);
    EXPECT_FALSE(payAlt(players[0], spell)) << "types unknown: not guessed";
}

TEST_F(ProwlkwTest, ACardWithoutProwlHasNoAlternativeCost)
{
    startGame();
    Server_Card *spell = castFromHand(players[0], "Test Plain");
    ASSERT_NE(spell, nullptr);
    combatDamage(game, 1, {"Creature", "Goblin"});
    setPool(players[0], "b", 1);
    EXPECT_FALSE(payAlt(players[0], spell));
}

TEST_F(ProwlkwTest, CombatDamageRecordsTheSourceTypesInTheTurnHistory)
{
    startGame();
    combatDamage(game, 1, {"Creature", "Goblin"});
    EXPECT_FALSE(game->getTurnHistory()->combatDamageSources.isEmpty());
}

TEST_F(ProwlkwTest, ThePaidAlternativeCostKindIsRecordedForProwled)
{
    startGame();
    Server_Card *spell = castFromHand(players[0], "Test Prowler");
    ASSERT_NE(spell, nullptr);
    combatDamage(game, 1, {"Creature", "Goblin"});
    setPool(players[0], "b", 1);
    ASSERT_TRUE(payAlt(players[0], spell));
    EXPECT_EQ(spell->getAltCostKind(), QStringLiteral("Prowl"));
    const rules::CardFacts facts = serverrules::factsOf(server.library, spell, true);
    EXPECT_TRUE(facts.altCostKindKnown);
    EXPECT_EQ(rules::ValidSelector::parse(QStringLiteral("Card.prowled")).matches(facts), rules::Match::Yes);

    startGame();
    Server_Card *plain = castFromHand(players[0], "Test Prowler");
    ASSERT_NE(plain, nullptr);
    setPool(players[0], "b", 4);
    Command_PayCost cmd;
    cmd.set_card_id(plain->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdPayCost(cmd, rc, ges), Response::RespOk);
    auto *paid = dynamic_cast<Response_PayCost *>(rc.getResponseExtension());
    ASSERT_TRUE(paid && paid->paid()) << paid->DebugString();
    EXPECT_TRUE(plain->getAltCostKind().isEmpty());
    const rules::CardFacts normal = serverrules::factsOf(server.library, plain, true);
    EXPECT_TRUE(normal.altCostKindKnown);
    EXPECT_EQ(rules::ValidSelector::parse(QStringLiteral("Card.prowled")).matches(normal), rules::Match::No);
}

} // namespace
