/** @file t8_842_alternative_and_cost_modifier_statics_test.cpp
 *  @brief AlternativeCost and ReduceCost statics: support checks on made-up copies of the scripts, and the
 *         ReduceCost tally that counts only the targets matching a selector.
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
#include <algorithm>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/cost_modifier.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/script_support.h>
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
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"charm", "Name:Test Charm\nManaCost:3 W\nTypes:Instant\nA:SP$ Draw | NumCards$ 1\n"},
    {"sorc", "Name:Test Sorcery\nManaCost:3 W\nTypes:Sorcery\nA:SP$ Draw | NumCards$ 1\n"},
    {"blacksorc", "Name:Test Black Sorcery\nManaCost:3 B\nTypes:Sorcery\nA:SP$ Draw | NumCards$ 1\n"},
    // Battlefield Thaumaturge shape: one less for each creature on the battlefield the spell targets.
    {"thaum", "Name:Test Thaumaturge\nManaCost:1 U\nTypes:Creature Human Wizard\nPT:1/1\n"
              "S:Mode$ ReduceCost | ValidCard$ Instant.YouCtrl,Sorcery.YouCtrl | Relative$ True | Type$ Spell | "
              "Amount$ ReduceCost | EffectZone$ All\n"
              "SVar:ReduceCost:TargetedObjectsDistinct$Valid Creature.inZoneBattlefield\n"},
    {"thaumyou", "Name:Test Thaumaturge You\nManaCost:1 U\nTypes:Creature Human Wizard\nPT:1/1\n"
                 "S:Mode$ ReduceCost | ValidCard$ Instant.YouCtrl,Sorcery.YouCtrl | Relative$ True | Type$ Spell | "
                 "Amount$ ReduceCost | EffectZone$ All\n"
                 "SVar:ReduceCost:TargetedObjectsDistinct$Valid Creature.YouCtrl+inZoneBattlefield\n"},
    // Fist of Suns shape.
    {"fist", "Name:Test Fist\nManaCost:3\nTypes:Artifact\n"
             "S:Mode$ AlternativeCost | ValidSA$ Spell | ValidPlayer$ You | Cost$ W U B R G | Description$ x\n"},
    // t8-1028: a grantor whose granted cost static is the receiver's own, and a lose-all-abilities spell.
    {"giver", "Name:Test Giver\nManaCost:2\nTypes:Artifact\n"
              "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddStaticAbility$ CutOne\n"
              "SVar:CutOne:Mode$ ReduceCost | ValidCard$ Instant.YouCtrl | Type$ Spell | Amount$ 1 | "
              "EffectZone$ Battlefield\n"},
    // Kaervek's Torch shape: while on the stack, spells that target it cost {2} more.
    {"torch", "Name:Test Torch\nManaCost:X R\nTypes:Sorcery\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 1\n"
              "S:Mode$ RaiseCost | ValidCard$ Card | Type$ Spell | Activator$ Player | Amount$ 2 | EffectZone$ Stack | "
              "ValidTarget$ Card.Self\n"},
    // The printed lines of Hurkyl's Final Meditation, Drought and Kaervek's Torch.
    {"hurkyl", "Name:Hurkyl's Final Meditation\nManaCost:4 U U U\nTypes:Instant\n"
               "S:Mode$ RaiseCost | Affected$ Card.Self | Type$ Spell | Condition$ NotPlayerTurn | EffectZone$ All | "
               "Amount$ 3\n"},
    {"drought", "Name:Drought\nManaCost:2 W W\nTypes:Enchantment\n"
                "S:Mode$ RaiseCost | Type$ Spell | ForEachShard$ Black | Cost$ Sac<1/Swamp> | EffectZone$ All\n"
                "S:Mode$ RaiseCost | Type$ Ability | ForEachShard$ Black | Cost$ Sac<1/Swamp> | EffectZone$ All\n"},
    {"kaervek", "Name:Kaervek's Torch\nManaCost:X R\nTypes:Sorcery\n"
                "A:SP$ DealDamage | ValidTgts$ Any | NumDmg$ X\n"
                "S:Mode$ RaiseCost | ValidTarget$ Spell.Self | Activator$ Player | Type$ Spell | Amount$ 2 | "
                "EffectZone$ Stack\nSVar:X:Count$xPaid\n"},
    {"frog", "Name:Test Frog\nManaCost:1 U\nTypes:Instant\n"
             "A:SP$ Animate | ValidTgts$ Creature | RemoveAllAbilities$ True | Power$ 1 | Toughness$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Charm", "Test Sorcery", "Test Thaumaturge", "Test Thaumaturge You",
                             "Test Fist", "Test Giver", "Test Frog", "Test Torch", "Hurkyl's Final Meditation",
                             "Drought", "Kaervek's Torch", "Test Black Sorcery"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8842Game : public ::testing::Test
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
                          .startingLifeTotal = 20,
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

    static void setPool(Server_Player *player, const QString &name, int value)
    {
        for (Server_Counter *c : player->getCounters()) {
            if (c->getName() == name) {
                ASSERT_TRUE(c->setCount(value) || c->getCount() == value);
                return;
            }
        }
        ADD_FAILURE() << "no counter " << name.toStdString();
    }

    static int pool(Server_Player *player, const QString &name)
    {
        for (const Server_Counter *c : player->getCounters()) {
            if (c->getName() == name) {
                return c->getCount();
            }
        }
        return -1;
    }

    static Response::ResponseCode aimAt(Server_Player *player, Server_Card *spell, Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(player->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    /// The previewed price of @p spell for @p player, or the response code text when it was not priced.
    static std::string price(Server_Player *player, const Server_Card *spell, bool alt = false, bool preview = true)
    {
        Command_PayCost cmd;
        cmd.set_card_id(spell->getId());
        cmd.set_preview(preview);
        if (alt) {
            cmd.set_alt_cost(true);
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode code = player->cmdPayCost(cmd, rc, ges);
        if (code != Response::RespOk) {
            return "refused";
        }
        const auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension());
        return re ? re->cost() : "none";
    }

    /// Whether the payer of @p spell is told that @p source changes its cost in a way the server doesn't price.
    static bool toldToCheck(Server_Player *player, const Server_Card *spell, const QString &source)
    {
        Command_PayCost cmd;
        cmd.set_card_id(spell->getId());
        cmd.set_preview(true);
        ResponseContainer rc(0);
        GameEventStorage ges;
        if (player->cmdPayCost(cmd, rc, ges) != Response::RespOk) {
            return false;
        }
        const auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension());
        return re && std::any_of(re->issues().begin(), re->issues().end(), [&](const std::string &issue) {
                   return QString::fromStdString(issue).contains(QStringLiteral("changed by ") + source);
               });
    }
};
} // namespace

// t8-1028: a cost static granted to a creature stops applying once that creature loses all abilities.
TEST_F(T8842Game, GrantedCostStaticStopsWhenTheReceiverLosesAllAbilities)
{
    startGame();
    put(players[0], "Test Giver");
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *charm = put(players[0], "Test Charm", ZoneNames::STACK);
    EXPECT_EQ(price(players[0], charm), "2 W") << "the granted reduction applies";

    Server_Card *frog = put(players[0], "Test Frog", ZoneNames::STACK);
    ASSERT_EQ(aimAt(players[0], frog, bear), Response::RespOk);
    Command_ResolveCard resolveCmd;
    resolveCmd.set_card_id(frog->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdResolveCard(resolveCmd, rc, ges), Response::RespOk);
    game->recomputeStatics(ges);
    EXPECT_EQ(price(players[0], charm), "3 W") << "the receiver lost the granted static";

    Command_UndoResolve undoCmd;
    ResponseContainer rc2(0);
    GameEventStorage ges2;
    ASSERT_EQ(players[0]->cmdUndoResolve(undoCmd, rc2, ges2), Response::RespOk);
    EXPECT_EQ(price(players[0], charm), "2 W") << "undo restores the grant";
}

// Kaervek's Torch: a cost raise on a stack card applies to a spell that targets it, and only while it is on the stack.
TEST_F(T8842Game, StackCardCostRaiseAppliesToSpellsTargetingIt)
{
    startGame();
    Server_Card *torch = put(players[0], "Test Torch", ZoneNames::STACK);
    Server_Card *spell = put(players[1], "Test Charm", ZoneNames::STACK);
    ASSERT_EQ(aimAt(players[1], spell, torch), Response::RespOk);
    EXPECT_EQ(price(players[1], spell), "5 W");
    Server_Card *other = put(players[1], "Test Sorcery", ZoneNames::STACK);
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_EQ(aimAt(players[1], other, bear), Response::RespOk);
    EXPECT_EQ(price(players[1], other), "3 W") << "a spell aimed elsewhere is not taxed";
}

// #4293: "this spell costs {3} more" is about Hurkyl's Final Meditation alone, not about a spell cast in response.
TEST_F(T8842Game, AThisSpellCostLineLeavesOtherSpellsAlone)
{
    startGame();
    Server_Player *active = game->getActivePlayer() == players[0]->getPlayerId() ? players[0] : players[1];
    Server_Player *other = active == players[0] ? players[1] : players[0];
    Server_Card *own = put(other, "Hurkyl's Final Meditation", ZoneNames::STACK);
    EXPECT_EQ(price(other, own), "7 U U U") << "not its caster's turn";
    EXPECT_EQ(price(active, put(active, "Test Charm", ZoneNames::STACK)), "3 W");
    EXPECT_EQ(price(other, put(other, "Test Sorcery", ZoneNames::STACK)), "3 W");
    EXPECT_EQ(price(active, put(active, "Hurkyl's Final Meditation", ZoneNames::STACK)), "4 U U U")
        << "its caster's turn, with another copy on the stack";
}

// #4293: a permanent's cost line about other spells starts working on the battlefield (CR 113.6).
TEST_F(T8842Game, APermanentSpellOnTheStackDoesNotChangeOtherCosts)
{
    startGame();
    put(players[0], "Test Thaumaturge", ZoneNames::STACK);
    Server_Card *spell = put(players[0], "Test Charm", ZoneNames::STACK);
    ASSERT_EQ(aimAt(players[0], spell, put(players[1], "Test Bear")), Response::RespOk);
    EXPECT_EQ(price(players[0], spell), "3 W");
    put(players[0], "Test Thaumaturge");
    EXPECT_EQ(price(players[0], spell), "2 W") << "one on the battlefield, one still on the stack";
}

TEST_F(T8842Game, DroughtOnTheStackAddsNoCost)
{
    startGame();
    Server_Card *spell = put(players[1], "Test Charm", ZoneNames::STACK);
    put(players[0], "Drought", ZoneNames::STACK);
    Server_Card *black = put(players[1], "Test Black Sorcery", ZoneNames::STACK);
    EXPECT_EQ(price(players[1], spell), "3 W");
    EXPECT_EQ(price(players[1], black), "3 B");
    EXPECT_FALSE(toldToCheck(players[1], black, "Drought"));
    put(players[0], "Drought");
    EXPECT_TRUE(toldToCheck(players[1], black, "Drought")) << "on the battlefield the payer is told to check it";
    EXPECT_EQ(price(players[1], spell), "3 W") << "a cost without a black mana symbol gets nothing added";
    EXPECT_FALSE(toldToCheck(players[1], spell, "Drought"));
}

TEST_F(T8842Game, KaerveksTorchStillTaxesTheSpellsThatTargetIt)
{
    startGame();
    Server_Card *torch = put(players[0], "Kaervek's Torch", ZoneNames::STACK);
    Server_Card *spell = put(players[1], "Test Charm", ZoneNames::STACK);
    EXPECT_NE(price(players[1], spell), "5 W");
    ASSERT_EQ(aimAt(players[1], spell, torch), Response::RespOk);
    EXPECT_EQ(price(players[1], spell), "5 W");
}

// Battlefield Thaumaturge: only a target that is a creature on the battlefield counts.
TEST_F(T8842Game, OnlyBattlefieldCreatureTargetsReduceTheCost)
{
    startGame();
    put(players[0], "Test Thaumaturge");
    Server_Card *spell = put(players[0], "Test Charm", ZoneNames::STACK);
    Server_Card *onField = put(players[1], "Test Bear");
    ASSERT_EQ(aimAt(players[0], spell, onField), Response::RespOk);
    EXPECT_EQ(price(players[0], spell), "2 W");
}

TEST_F(T8842Game, CreatureCardsInOtherZonesDoNotReduceTheCost)
{
    startGame();
    put(players[0], "Test Thaumaturge");
    for (const char *zoneName : {ZoneNames::GRAVE, ZoneNames::EXILE}) {
        Server_Card *spell = put(players[0], "Test Charm", ZoneNames::STACK);
        Server_Card *card = put(players[1], "Test Bear", zoneName);
        ASSERT_NE(card, nullptr);
        ASSERT_EQ(aimAt(players[0], spell, card), Response::RespOk) << zoneName;
        const std::string got = price(players[0], spell);
        EXPECT_TRUE(got == "3 W") << zoneName << " priced " << got;
    }
}

TEST_F(T8842Game, ControllerSelectorSeparatesYourCreatureFromTheirs)
{
    startGame();
    put(players[0], "Test Thaumaturge You");
    Server_Card *mine = put(players[0], "Test Bear");
    Server_Card *theirs = put(players[1], "Test Bear");
    Server_Card *spell = put(players[0], "Test Charm", ZoneNames::STACK);
    ASSERT_EQ(aimAt(players[0], spell, theirs), Response::RespOk);
    EXPECT_EQ(price(players[0], spell), "3 W");
    Server_Card *spell2 = put(players[0], "Test Sorcery", ZoneNames::STACK);
    ASSERT_EQ(aimAt(players[0], spell2, mine), Response::RespOk);
    EXPECT_EQ(price(players[0], spell2), "2 W");
}

// Fist of Suns: a battlefield permanent's cost for its controller's spells, applied when the spell is paid.
TEST_F(T8842Game, FistOfSunsShapeGrantsTheFiveColorCostToItsControllerOnly)
{
    startGame();
    put(players[0], "Test Fist");
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::STACK);
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::STACK);
    EXPECT_EQ(price(players[0], mine, true), "W U B R G");
    EXPECT_EQ(price(players[1], theirs, true), "refused");
    EXPECT_EQ(price(players[0], mine), "1 G") << "the printed cost is still offered";
}

TEST_F(T8842Game, FistOfSunsPaymentSpendsFiveColorsAndUndoRestoresThem)
{
    startGame();
    put(players[0], "Test Fist");
    Server_Card *bear = put(players[0], "Test Charm", ZoneNames::STACK);
    for (const char *c : {"w", "u", "b", "r", "g"}) {
        setPool(players[0], c, 1);
    }
    Command_PayCost cmd;
    cmd.set_card_id(bear->getId());
    cmd.set_alt_cost(true);
    auto *payment = cmd.mutable_payment();
    payment->set_w(1);
    payment->set_u(1);
    payment->set_b(1);
    payment->set_r(1);
    payment->set_g(1);
    ResponseContainer rc(0);
    GameEventStorage ges;
    const Response::ResponseCode code = players[0]->cmdPayCost(cmd, rc, ges);
    std::string notices;
    for (const auto *item : ges.getGameEventList()) {
        notices += item->getGameEvent().ShortDebugString();
    }
    ASSERT_EQ(code, Response::RespOk) << notices;
    for (const char *c : {"w", "u", "b", "r", "g"}) {
        EXPECT_TRUE(pool(players[0], c) == 0) << c << "=" << pool(players[0], c);
    }
    Command_UndoMana undo;
    ResponseContainer rc2(0);
    GameEventStorage ges2;
    ASSERT_EQ(players[0]->cmdUndoMana(undo, rc2, ges2), Response::RespOk);
    for (const char *c : {"w", "u", "b", "r", "g"}) {
        EXPECT_EQ(pool(players[0], c), 1) << c;
    }
}

namespace
{
QString reasonsOf(const char *text)
{
    const rules::CardScript script = rules::CardScript::parse(QString::fromUtf8(text));
    const rules::FaceSupport support = rules::checkSupport(script.faces.first());
    QStringList all = support.vetoReasons;
    for (const auto &ab : support.abilities) {
        all += ab.reasons;
    }
    return all.join(QLatin1Char(','));
}
} // namespace

// Battlefield Thaumaturge: one less for each creature the spell targets.
TEST(T8842Statics, ReduceCostPerTargetedCreatureIsRead)
{
    EXPECT_EQ(
        reasonsOf("Name:A\nManaCost:1 U\nTypes:Creature Human Wizard\n"
                  "S:Mode$ ReduceCost | ValidCard$ Instant.YouCtrl,Sorcery.YouCtrl | Relative$ True | Type$ Spell | "
                  "Amount$ ReduceCost | EffectZone$ All | Description$ x\n"
                  "SVar:ReduceCost:TargetedObjectsDistinct$Valid Creature.inZoneBattlefield\n")
            .toStdString(),
        "");
}

TEST(T8842Statics, TargetedSelectorTallyKeepsItsSelector)
{
    const rules::CardScript script = rules::CardScript::parse(
        QStringLiteral("Name:A\nManaCost:1 U\nTypes:Creature\n"
                       "S:Mode$ ReduceCost | ValidCard$ Instant.YouCtrl | Relative$ True | Type$ Spell | Amount$ R | "
                       "EffectZone$ All\nSVar:R:TargetedObjectsDistinct$Valid Creature.inZoneBattlefield\n"));
    const rules::ScriptAbility &line = script.faces.first().statics.first();
    const rules::CostModifier mod = rules::CostModifier::parse(line, script.faces.first().svars);
    EXPECT_TRUE(mod.reasons.isEmpty());
    EXPECT_EQ(mod.tally, rules::CostModifier::Tally::TargetedObjectsDistinct);
    EXPECT_TRUE(mod.tallyFiltered);
}

TEST(T8842Statics, UnreadableSelectorStaysRefused)
{
    EXPECT_NE(reasonsOf("Name:A\nManaCost:1 U\nTypes:Creature\n"
                        "S:Mode$ ReduceCost | ValidCard$ Instant.YouCtrl | Relative$ True | Type$ Spell | Amount$ R | "
                        "EffectZone$ All\nSVar:R:TargetedObjectsDistinct$Valid Creature.withFoo$Bar\n")
                  .toStdString(),
              "");
}

// Fist of Suns / Jodah / Leyline of Mutation: a battlefield permanent's cost for your spells.
TEST(T8842Statics, FiveColorCostForYourSpellsIsRead)
{
    EXPECT_EQ(reasonsOf("Name:A\nManaCost:1 U\nTypes:Artifact\n"
                        "S:Mode$ AlternativeCost | ValidSA$ Spell | ValidPlayer$ You | Cost$ W U B R G | "
                        "Description$ x\n")
                  .toStdString(),
              "");
}

// Dream Halls: a battlefield permanent's discard cost for any spell is read.
TEST(T8842Statics, DiscardCostForAnySpellIsRead)
{
    EXPECT_EQ(
        reasonsOf("Name:A\nManaCost:3 U U\nTypes:Enchantment\n"
                  "S:Mode$ AlternativeCost | ValidSA$ Spell | Cost$ Discard<1/Card.SharesColorWith/color sharing> | "
                  "Description$ x\n")
            .toStdString(),
        "");
}

// Still refused: a Command-zone source (Vanguard), two discard picks (Foil), and activated-ability alternatives.
TEST(T8842Statics, UnrunnableFormsStayRefused)
{
    EXPECT_EQ(reasonsOf("Name:A\nTypes:Vanguard\n"
                        "S:Mode$ AlternativeCost | ValidSA$ Spell | ValidPlayer$ You | Cost$ W U B R G | "
                        "EffectZone$ Command\n")
                  .toStdString(),
              "static:AlternativeCost:other-spells");
    EXPECT_EQ(reasonsOf("Name:A\nManaCost:1 U\nTypes:Instant\n"
                        "S:Mode$ AlternativeCost | ValidSA$ Spell.Self | EffectZone$ All | "
                        "Cost$ Discard<1/Island> Discard<1/Card.Other>\n")
                  .toStdString(),
              "static:AlternativeCost:cost:several-picks");
    EXPECT_EQ(reasonsOf("Name:A\nTypes:Creature\n"
                        "S:Mode$ AlternativeCost | ValidSA$ Activated.Equip | ValidPlayer$ You | Cost$ 0\n")
                  .toStdString(),
              "static:AlternativeCost");
}
