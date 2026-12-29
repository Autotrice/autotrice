/** @file train_t8_571_freerunning_and_the_combat_damage_source_recor_test.cpp
 *  @brief Freerunning, and the combat-damage source record (also Prowl)
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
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
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/alt_cast_spec.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/spell_ability_selector.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng;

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
    {"bluebear", "Name:Test Blue Bear\nManaCost:1 U\nTypes:Creature Illusion\nPT:2/2\n"},
    {"swamp", "Name:Swamp\nTypes:Basic Land Swamp\n"},
    {"runner", "Name:Test Runner\nManaCost:3 B\nTypes:Instant\nK:Freerunning:U B\nA:SP$ Draw | NumCards$ 1\n"},
    {"returner", "Name:Test Returner\nManaCost:3 U\nTypes:Instant\nK:Freerunning:Return<1/Creature.Blue/blue "
                 "creature>\nA:SP$ Draw | "
                 "NumCards$ 1\n"},
    {"xrunner", "Name:Test XRunner\nManaCost:X R\nTypes:Instant\nK:Freerunning:X R\nA:SP$ Draw | NumCards$ 1\n"},
    {"prowler",
     "Name:Test Prowler\nManaCost:3 B\nTypes:Tribal Instant Goblin Rogue\nK:Prowl:B\nA:SP$ Draw | NumCards$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Runner", "main");
    deck.addCard("Test Returner", "main");
    deck.addCard("Test Blue Bear", "main");
    deck.addCard("Test Prowler", "main");
    for (int i = 0; i < 26; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class FreerunningTest : public ::testing::Test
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

Response_PayCost payAltCost(Server_Player *p, const Server_Card *spell, bool *ok = nullptr)
{
    Command_PayCost cmd;
    cmd.set_card_id(spell->getId());
    cmd.set_alt_cost(true);
    GameEventStorage ges;
    ResponseContainer rc(0);
    p->cmdPayCost(cmd, rc, ges);
    Response_PayCost out;
    auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension());
    if (re) {
        out = *re;
    }
    if (ok) {
        *ok = re && re->paid() && re->alt_cost_paid();
    }
    return out;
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

int pool(Server_Player *p, const QString &name)
{
    for (Server_Counter *c : p->getCounters()) {
        if (c->getName() == name) {
            return c->getCount();
        }
    }
    return -1;
}

/// A source with @p types dealt 2 combat damage to @p victim; @p controller controlled it.
void combatDamage(Server_Game *game,
                  int controller,
                  int victim,
                  const QStringList &types,
                  bool commander = false,
                  bool known = true)
{
    TriggerEvent event;
    event.kind = rules::TriggerSpec::Event::DamageDone;
    event.damageToPlayer = true;
    event.damagedPlayerId = victim;
    event.combatDamage = true;
    event.eventAmount = 2;
    event.controllerId = controller;
    event.facts.typesKnown = known;
    event.facts.types = types;
    event.facts.commanderKnown = true;
    event.facts.isCommander = commander;
    game->noteDamageTally(event);
}

TEST_F(FreerunningTest, CombatDamageIsRecordedWithItsSourceControllerAndCommanderFlag)
{
    startGame();
    combatDamage(game, 0, 1, {"Creature", "Assassin"}, true);
    const auto &hits = game->getTurnHistory()->combatDamageSources;
    ASSERT_EQ(hits.size(), 1);
    EXPECT_EQ(hits.first().controllerId, 0);
    EXPECT_EQ(hits.first().playerId, 1);
    EXPECT_TRUE(hits.first().isCommander);
    EXPECT_TRUE(hits.first().types.contains(QStringLiteral("Assassin")));
}

TEST_F(FreerunningTest, FreerunningIsParsedAsAnAltCostFromHand)
{
    startGame();
    const auto script = server.library.find("Test Runner");
    ASSERT_TRUE(script);
    const auto alts = rules::AlternativeCostStatic::forSpell(script.script->faces.first());
    ASSERT_EQ(alts.size(), 1);
    EXPECT_TRUE(alts.first().isSupported()) << alts.first().reasons.join(", ").toStdString();
    EXPECT_TRUE(alts.first().freerunning);
    EXPECT_TRUE(alts.first().isCastMode(QStringLiteral("Freerunning")));
    EXPECT_TRUE(rules::castModeIsRun(QStringLiteral("Freerunning")));
    const auto xs = rules::AlternativeCostStatic::forSpell(server.library.find("Test XRunner").script->faces.first());
    ASSERT_EQ(xs.size(), 1);
    EXPECT_FALSE(xs.first().isSupported()) << "an X freerunning cost stays manual";
}

TEST_F(FreerunningTest, FreerunningIsChargedAfterYourAssassinHitAPlayer)
{
    startGame();
    Server_Card *spell = castFromHand(players[0], "Test Runner");
    ASSERT_NE(spell, nullptr);
    setPool(players[0], "u", 1);
    setPool(players[0], "b", 1);
    bool ok = false;
    payAltCost(players[0], spell, &ok);
    EXPECT_FALSE(ok) << "no combat damage yet";
    combatDamage(game, 0, 1, {"Creature", "Assassin"});
    const Response_PayCost r = payAltCost(players[0], spell, &ok);
    EXPECT_TRUE(ok) << r.DebugString();
    EXPECT_EQ(pool(players[0], "u"), 0);
    EXPECT_EQ(pool(players[0], "b"), 0) << "charged {U}{B}, not the 4 of the mana cost";
}

TEST_F(FreerunningTest, FreerunningIsRefusedForAnOpponentsAssassinOrANonAssassin)
{
    startGame();
    Server_Card *spell = castFromHand(players[0], "Test Runner");
    ASSERT_NE(spell, nullptr);
    setPool(players[0], "u", 1);
    setPool(players[0], "b", 1);
    combatDamage(game, 1, 2, {"Creature", "Assassin"});
    combatDamage(game, 0, 1, {"Creature", "Goblin"});
    bool ok = false;
    payAltCost(players[0], spell, &ok);
    EXPECT_FALSE(ok);
    EXPECT_EQ(pool(players[0], "u"), 1) << "refused, not charged";
}

TEST_F(FreerunningTest, FreerunningAcceptsYourCommanderWhateverItsTypes)
{
    startGame();
    Server_Card *spell = castFromHand(players[0], "Test Runner");
    ASSERT_NE(spell, nullptr);
    setPool(players[0], "u", 1);
    setPool(players[0], "b", 1);
    combatDamage(game, 0, 1, {"Creature", "Elf"}, true);
    bool ok = false;
    payAltCost(players[0], spell, &ok);
    EXPECT_TRUE(ok);
}

TEST_F(FreerunningTest, FreerunningWithUnreadableSourceTypesStaysManual)
{
    startGame();
    Server_Card *spell = castFromHand(players[0], "Test Runner");
    ASSERT_NE(spell, nullptr);
    setPool(players[0], "u", 1);
    setPool(players[0], "b", 1);
    combatDamage(game, 0, 1, {}, false, false);
    bool ok = false;
    payAltCost(players[0], spell, &ok);
    EXPECT_FALSE(ok);
}

TEST_F(FreerunningTest, FreerunningReturnCostReturnsABlueCreatureAndUndoRestoresIt)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *blue = put(p, "Test Blue Bear");
    Server_Card *green = put(p, "Test Bear");
    ASSERT_NE(blue, nullptr);
    ASSERT_NE(green, nullptr);
    Server_Card *spell = castFromHand(p, "Test Returner");
    ASSERT_NE(spell, nullptr);
    bool ok = false;
    payAltCost(p, spell, &ok);
    EXPECT_FALSE(ok) << "no combat damage yet";
    EXPECT_NE(zone(p, ZoneNames::TABLE)->getCard(blue->getId()), nullptr);
    combatDamage(game, 0, 1, {"Creature", "Assassin"});
    payAltCost(p, spell, &ok);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "asks which blue creature to return";
    const PendingResolve *prompt = game->getPendingResolve();
    ASSERT_EQ(prompt->spec.options.size(), 1) << "only the blue creature is a choice";
    EXPECT_EQ(prompt->spec.options.first().cardId, blue->getId());
    Command_PromptResponse answer;
    answer.set_prompt_id(prompt->promptId);
    answer.add_option(0);
    ResponseContainer rc(0);
    GameEventStorage ges;
    EXPECT_EQ(p->cmdPromptResponse(answer, rc, ges), Response::RespOk);
    EXPECT_NE(zone(p, ZoneNames::HAND)->getCard(blue->getId()), nullptr) << "returned to hand";
    Command_UndoMana undo;
    ResponseContainer rc2(0);
    GameEventStorage ges2;
    EXPECT_EQ(p->cmdUndoMana(undo, rc2, ges2), Response::RespOk);
    EXPECT_NE(zone(p, ZoneNames::TABLE)->getCard(blue->getId()), nullptr);
}

TEST_F(FreerunningTest, ProwlNowNeedsTheSharedTypeSourceToBeYours)
{
    startGame();
    Server_Card *spell = castFromHand(players[0], "Test Prowler");
    ASSERT_NE(spell, nullptr);
    setPool(players[0], "b", 1);
    combatDamage(game, 1, 2, {"Creature", "Rogue"});
    bool ok = false;
    payAltCost(players[0], spell, &ok);
    EXPECT_FALSE(ok) << "an opponent's Rogue does not count (CR 702.76a)";
    combatDamage(game, 0, 1, {"Creature", "Rogue"});
    payAltCost(players[0], spell, &ok);
    EXPECT_TRUE(ok);
}

} // namespace
