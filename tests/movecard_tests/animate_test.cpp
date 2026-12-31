/** @file animate_test.cpp
 *  @brief Tests for Animate until end of turn (ANIM-S1b): support check, set P/T, added types and keywords, turn-end
 *         expiry, undo, a self animation, unsupported refusals. Made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_duration.h"
#include "game/effect_handler.h"
#include "game/effect_support_token_planner.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QProcessEnvironment>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/animate_spec.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// (grouped suite: its RNG_Abstract *rng comes from the shared test main)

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
    {"awaken", "Name:Test Awaken\nManaCost:1 G\nTypes:Instant\nA:SP$ Animate | ValidTgts$ Land | Power$ 3 | Toughness$ "
               "3 | Types$ Creature,Elemental | Keywords$ Haste\n"},
    {"bless",
     "Name:Test Bless\nManaCost:1 G\nTypes:Instant\nA:SP$ Animate | ValidTgts$ Creature | Power$ 5 | Toughness$ 5\n"},
    {"forever", "Name:Test Forever\nManaCost:1 G\nTypes:Instant\nA:SP$ Animate | ValidTgts$ Land | Power$ 3 | "
                "Toughness$ 3 | Types$ Creature | Duration$ Permanent\n"},
    {"rally", "Name:Test Rally\nManaCost:2 G\nTypes:Sorcery\nA:SP$ AnimateAll | ValidCards$ Land.YouCtrl | Power$ 2 | "
              "Toughness$ 2 | Types$ Creature | Keywords$ Haste\n"},
    {"targetedrally", "Name:Test Targeted Rally\nManaCost:1 G\nTypes:Sorcery\n"
                      "A:SP$ AnimateAll | ValidTgts$ Player | ValidCards$ Land | Power$ 3 | Toughness$ 3 | "
                      "Types$ Creature\n"},
    {"handrally",
     "Name:Test Hand Rally\nManaCost:1\nTypes:Sorcery\nA:SP$ AnimateAll | ValidCards$ Creature.YouOwn | "
     "Zone$ Hand | staticAbilities$ ReduceCost | Duration$ Perpetual\n"
     "SVar:ReduceCost:Mode$ ReduceCost | ValidCard$ Card.Self | Type$ Spell | Amount$ 1 | EffectZone$ All\n"},
    {"rallyforever", "Name:Test Rally Forever\nManaCost:2 G\nTypes:Sorcery\nA:SP$ AnimateAll | ValidCards$ Land | "
                     "Power$ 1 | Toughness$ 1 | Types$ Creature | Duration$ Permanent\n"},
    {"hostly", "Name:Test Hostly\nManaCost:2 G\nTypes:Sorcery\nA:SP$ Animate | ValidTgts$ Land | Power$ 1 | Toughness$ "
               "1 | Duration$ UntilHostLeavesPlay\n"},
    {"stay", "Name:Test Stay\nManaCost:1 G\nTypes:Instant\nA:SP$ Animate | ValidTgts$ Land | Power$ 3 | Toughness$ 3 | "
             "Types$ Creature | Duration$ UntilYourNextTurn\n"},
    {"meadow", "Name:Test Meadow\nTypes:Land\n"},
    {"forest", "Name:Test Forest\nTypes:Land Forest\n"},
    {"terra", "Name:Test Terra\nManaCost:2 G\nTypes:Sorcery\nA:SP$ AnimateAll | ValidCards$ Land | Types$ Swamp | "
              "RemoveLandTypes$ True\n"},
    {"prism", "Name:Test Prism\nManaCost:2 G\nTypes:Sorcery\nA:SP$ AnimateAll | ValidCards$ Creature.YouCtrl | "
              "AddAllCreatureTypes$ True\n"},
    {"unknownrally", "Name:Test Unknown Rally\nManaCost:1 G\nTypes:Sorcery\nA:SP$ AnimateAll | "
                     "ValidCards$ Creature.kicked | Power$ 1 | Toughness$ 1\n"},
    {"manarally", "Name:Test Mana Rally\nManaCost:R\nTypes:Instant\nA:SP$ Mana | Produced$ R | Amount$ 1 | "
                  "SubAbility$ DBRally\nSVar:DBRally:DB$ AnimateAll | ValidCards$ Creature.YouCtrl+attacking | "
                  "Power$ 1 | Toughness$ 1\n"},
    {"mimic", "Name:Test Mimic\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\nA:AB$ ChooseType | Cost$ 0 | Defined$ You | "
              "Type$ Creature | ValidTypes$ Elf | SubAbility$ DBAnimate\nSVar:DBAnimate:DB$ Animate | Types$ "
              "ChosenType | RemoveCreatureTypes$ True\n"},
    {"licid", "Name:Test Licid\nManaCost:1 G\nTypes:Creature Licid\nPT:1/1\n"
              "A:AB$ Animate | Cost$ 0 | Defined$ Self | RemoveThisAbility$ True | Duration$ Permanent | "
              "RevertCost$ G | Keywords$ Enchant:Creature | Types$ Enchantment,Aura | RemoveCardTypes$ True | "
              "RemoveEnchantmentTypes$ True | SubAbility$ DBAttach\n"
              "SVar:DBAttach:DB$ Attach | ValidTgts$ Creature | AILogic$ Pump\n"
              "S:Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | AddKeyword$ Flanking\n"},
    {"hatchery", "Name:Test Hatchery\nManaCost:1\nTypes:Artifact\nA:AB$ Token | Cost$ 0 | TokenScript$ chosen_test | "
                 "TokenTypes$ ChosenType | TokenOwner$ You | TokenColors$ ChosenColor | TokenPower$ 3 | "
                 "TokenToughness$ 3\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"mirror", "Name:Test Mirror\nManaCost:0\nTypes:Artifact Creature Golem\nPT:1/1\n"
               "A:AB$ ExchangePower | Cost$ 0 | ValidTgts$ Creature | Defined$ Self | Duration$ UntilEndOfCombat\n"},
    {"schemer", "Name:Test Schemer\nManaCost:W U B\nTypes:Creature Wizard\nPT:1/4\nA:AB$ Animate | Cost$ 0 | "
                "ValidTgts$ Enchantment.nonAura+YouCtrl | Power$ X | Toughness$ X | Types$ Creature | Duration$ "
                "Permanent\nSVar:X:Targeted$CardManaCost\n"},
    {"shrine", "Name:Test Shrine\nManaCost:3 W\nTypes:Enchantment\n"},
    {"colorpair", "Name:Test Color Pair\nManaCost:1\nTypes:Enchantment\n"
                  "S:Mode$ Continuous | Affected$ Creature | SetColor$ Blue & Red\n"},
    {"colorbleach", "Name:Test Color Bleach\nManaCost:1\nTypes:Enchantment\n"
                    "S:Mode$ Continuous | Affected$ Creature.YouCtrl | SetColor$ Colorless\n"},
    {"colorchosen", "Name:Test Color Chosen\nManaCost:2\nTypes:Artifact Creature\nPT:2/2\n"
                    "S:Mode$ Continuous | AffectedDefined$ Self | SetColor$ ChosenColor\n"},
    {"colorcda", "Name:Test Color CDA\nManaCost:2\nTypes:Creature\nPT:2/2\n"
                 "S:Mode$ Continuous | CharacteristicDefining$ True | SetColor$ All\n"},
    {"colorallzones", "Name:Test Color All Zones\nManaCost:2 G\nTypes:Creature\nPT:2/2\n"
                      "S:Mode$ Continuous | EffectZone$ All | Affected$ Card.Self | CharacteristicDefining$ False | "
                      "SetColor$ All\n"},
    {"colorgated", "Name:Test Color Gated\nManaCost:1\nTypes:Artifact\n"
                   "S:Mode$ Continuous | Affected$ Creature | SetColor$ White | IsPresent$ Enchantment.YouCtrl\n"},
    {"coloranim", "Name:Test Color Anim\nManaCost:1 R\nTypes:Instant\n"
                  "A:SP$ Animate | ValidTgts$ Creature | Colors$ Red | OverwriteColors$ True\n"},
};

/// The real script of @p file ("a/azorius_keyrune.txt"), or an empty string when FORGE_CARDSFOLDER is unset.
QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

const char *kRealScripts[][2] = {
    {"a/azorius_keyrune.txt", "keyrune"},
    {"a/amoeboid_changeling.txt", "changeling"},
    {"c/cyberdrive_awakener.txt", "cyberdrive"},
    {"d/dragonrage.txt", "dragonrage"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Awaken",         "Test Awaken",         "Test Bless",         "Test Forever",
                             "Test Rally",          "Test Targeted Rally", "Test Rally Forever", "Test Hostly",
                             "Test Stay",           "Test Forest",         "Test Terra",         "Test Terra",
                             "Test Prism",          "Test Prism",          "Test Mimic",         "Azorius Keyrune",
                             "Amoeboid Changeling", "Test Schemer",        "Test Shrine",        "Test Color Pair",
                             "Test Color Bleach",   "Test Color Chosen",   "Test Color CDA",     "Test Color All Zones",
                             "Test Color Gated",    "Test Color Anim",     "Test Licid",         "Test Mirror",
                             "Test Hand Rally",     "Test Hatchery",       "Test Unknown Rally", "Test Mana Rally",
                             "Cyberdrive Awakener", "Dragonrage"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 6; ++i) {
        deck.addCard(i % 2 ? "Test Bear" : "Test Meadow", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class AnimateTest : public ::testing::Test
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
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        server.library.addTokenScript("chosen_test",
                                      "Name:ChosenType Token\nManaCost:no cost\nTypes:Creature\nPT:2/2\n");
        for (const auto &[file, name] : kRealScripts) {
            const QString text = realScript(file);
            if (!text.isEmpty()) {
                server.library.addScript(name, text);
            }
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

    static int pool(Server_Player *player, const QString &counterName)
    {
        for (const Server_Counter *counter : player->getCounters()) {
            if (counter->getName() == counterName) {
                return counter->getCount();
            }
        }
        return 0;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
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

    /// Activates ability @p index of @p card and resolves the token it puts on the stack.
    Response::ResponseCode
    activateAndResolve(Server_Player *player, Server_Card *card, int index, GameEventStorage &ges)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(index);
        ResponseContainer rc(0);
        const Response::ResponseCode code = player->cmdActivateAbility(cmd, rc, ges);
        if (code != Response::RespOk) {
            return code;
        }
        return resolve(player, player->getZones().value(ZoneNames::STACK)->getCards().last(), ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

TEST_F(AnimateTest, SupportCheck)
{
    using rules::ScriptAbility;
    const auto reasons = [](const char *line) {
        return rules::checkAbilityLink(ScriptAbility::parse(line), false, nullptr);
    };
    EXPECT_TRUE(reasons("SP$ Animate | ValidTgts$ Land | Power$ 3 | Toughness$ 3 | Types$ Creature").isEmpty());
    EXPECT_TRUE(
        reasons("AB$ Animate | Defined$ Self | Power$ 2 | Toughness$ 2 | Types$ Creature,Golem | Keywords$ Flying")
            .isEmpty());
    EXPECT_TRUE(reasons("SP$ Animate | ValidTgts$ Land | Power$ 3 | Toughness$ 3 | Duration$ Permanent").isEmpty());
    // R1: UntilHostLeavesPlay is a source-tied duration now; an unknown duration is still refused
    EXPECT_TRUE(
        reasons("SP$ Animate | ValidTgts$ Land | Power$ 3 | Toughness$ 3 | Duration$ UntilHostLeavesPlay").isEmpty());
    EXPECT_FALSE(reasons("SP$ Animate | ValidTgts$ Land | Power$ 3 | Toughness$ 3 | Duration$ Perpetual").isEmpty());
    EXPECT_TRUE(reasons("SP$ AnimateAll | ValidCards$ Land | Power$ 3 | Toughness$ 3").isEmpty());
    EXPECT_TRUE(reasons("SP$ AnimateAll | ValidTgts$ Player | ValidCards$ Land | Power$ 3 | Toughness$ 3 | "
                        "Types$ Creature")
                    .isEmpty());
    EXPECT_FALSE(
        reasons("SP$ AnimateAll | ValidTgts$ Creature | ValidCards$ Land | Power$ 3 | Toughness$ 3").isEmpty());
    EXPECT_TRUE(reasons("SP$ Animate | Defined$ Self | Power$ 3 | Toughness$ 3 | Colors$ Red").isEmpty());
    EXPECT_TRUE(reasons("SP$ Animate | Defined$ Self | Power$ 3 | Toughness$ 3 | Colors$ ChosenColor").isEmpty());
    EXPECT_TRUE(reasons("SP$ Animate | Defined$ Self | RemoveAllAbilities$ True").isEmpty());
    EXPECT_FALSE(reasons("SP$ Animate | Defined$ Self | RemoveAllAbilities$ False").isEmpty());
    EXPECT_FALSE(reasons("SP$ Animate | Defined$ Self | Power$ 3 | Toughness$ 3 | Abilities$ Foo").isEmpty());
    EXPECT_TRUE(reasons("SP$ Animate | Defined$ Self | Power$ 3 | Toughness$ 3 | RemoveCreatureTypes$ True").isEmpty());
    EXPECT_TRUE(reasons("SP$ Animate | Defined$ Self | Types$ Artifact | RemoveCardTypes$ True").isEmpty());
    // M5c: a Licid's animation into an Aura, with the ability it removes and the cost to end it.
    EXPECT_TRUE(reasons("AB$ Animate | Cost$ G T | Defined$ Self | RemoveThisAbility$ True | Duration$ Permanent | "
                        "RevertCost$ G | Keywords$ Enchant:Creature | Types$ Enchantment,Aura | "
                        "RemoveCardTypes$ True | RemoveEnchantmentTypes$ True")
                    .isEmpty());
}

TEST_F(AnimateTest, AnimatesALandUntilTheTurnEndsAndUndoTakesItBack)
{
    startGame();
    Server_Card *land = put(players[0], "Test Meadow", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Awaken", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, land), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    game->recomputeStatics(ges);
    EXPECT_EQ(land->getPT(), QString("3/3"));
    EXPECT_TRUE(game->eotTypesOf(0, land->getId()).contains("Creature"));
    EXPECT_TRUE(game->eotKeywordsOf(0, land->getId()).contains("Haste"));
    const rules::CardFacts facts = serverrules::factsOf(server.library, land, true);
    EXPECT_TRUE(facts.types.contains("Creature"));
    EXPECT_TRUE(facts.types.contains("Land"));
    game->setActivePlayer(1);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    EXPECT_TRUE(land->getPT().isEmpty());
    EXPECT_FALSE(serverrules::factsOf(server.library, land, true).types.contains("Creature"));

    Server_Card *spell2 = put(players[0], "Test Awaken", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell2, land), Response::RespOk);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], spell2, ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    game->recomputeStatics(ges2);
    EXPECT_EQ(land->getPT(), QString("3/3"));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    game->recomputeStatics(ges2);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    EXPECT_TRUE(land->getPT().isEmpty());
}

TEST_F(AnimateTest, SetPowerReplacesThePrintedOneAndCountersStillApply)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Bless", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    game->recomputeStatics(ges);
    EXPECT_EQ(bear->getPT(), QString("5/5"));
    game->setActivePlayer(1);
    EXPECT_EQ(bear->getPT(), QString("2/2"));
}

TEST_F(AnimateTest, PermanentDurationSurvivesTheTurnAndLeavesWithThePermanent)
{
    startGame();
    Server_Card *land = put(players[0], "Test Meadow", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Forever", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, land), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    game->recomputeStatics(ges);
    EXPECT_EQ(land->getPT(), QString("3/3"));
    game->setActivePlayer(1);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    EXPECT_EQ(land->getPT(), QString("3/3"));
    EXPECT_TRUE(serverrules::factsOf(server.library, land, true).types.contains("Creature"));
    // leaving the battlefield drops it
    Server_CardZone *table = players[0]->getZones().value(ZoneNames::TABLE);
    Server_CardZone *grave = players[0]->getZones().value(ZoneNames::GRAVE);
    CardToMove move;
    move.set_card_id(land->getId());
    GameEventStorage moveGes;
    ASSERT_EQ(players[0]->moveCard(moveGes, table, {&move}, grave, 0, 0), Response::RespOk);
    game->recomputeStatics(moveGes);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST_F(AnimateTest, UntilYourNextTurnSurvivesTheTurnAndLapsesAtYourNextTurn)
{
    EXPECT_TRUE(rules::checkAbilityLink(
                    rules::ScriptAbility::parse(
                        "SP$ Animate | ValidTgts$ Land | Power$ 3 | Toughness$ 3 | Duration$ UntilYourNextTurn"),
                    false, nullptr)
                    .isEmpty());
    startGame();
    Server_Card *land = put(players[0], "Test Meadow", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Stay", ZoneNames::STACK);
    ASSERT_NE(land, nullptr);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(arrow(players[0], spell, land), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    game->setActivePlayer(1);
    EXPECT_EQ(game->getEotBuffs().size(), 1);
    game->setActivePlayer(0);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST_F(AnimateTest, UntilHostLeavesPlayOfASpellIsAlreadyOver)
{
    startGame();
    Server_Card *land = put(players[0], "Test Meadow", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Hostly", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, land), Response::RespOk);
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST_F(AnimateTest, AnimateAllAnimatesEveryMatchingPermanentAsOneUndoUnit)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Meadow", ZoneNames::TABLE);
    Server_Card *mine2 = put(players[0], "Test Meadow", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Meadow", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Rally", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(game->getEotBuffs().size(), 2);
    game->recomputeStatics(ges);
    EXPECT_EQ(mine->getPT(), QString("2/2"));
    EXPECT_EQ(mine2->getPT(), QString("2/2"));
    EXPECT_TRUE(game->eotKeywordsOf(0, mine->getId()).contains("Haste"));
    EXPECT_EQ(bear->getPT(), QString("2/2")); // printed, untouched
    EXPECT_TRUE(game->eotTypesOf(0, bear->getId()).isEmpty());
    EXPECT_TRUE(theirs->getPT().isEmpty());
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    game->recomputeStatics(ges);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    EXPECT_TRUE(mine->getPT().isEmpty());
    EXPECT_TRUE(mine2->getPT().isEmpty());
}

TEST_F(AnimateTest, AnimateAllOfATargetedPlayersLandsAnimatesOnlyTheirsAndUndoes)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Meadow", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Meadow", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Targeted Rally", ZoneNames::STACK);
    ASSERT_TRUE(mine && theirs && spell);
    ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    game->recomputeStatics(ges);
    EXPECT_TRUE(mine->getPT().isEmpty());
    EXPECT_FALSE(serverrules::factsOf(server.library, mine, true).types.contains("Creature"));
    EXPECT_EQ(theirs->getPT(), QString("3/3"));
    EXPECT_TRUE(serverrules::factsOf(server.library, theirs, false).types.contains("Creature"));
    EXPECT_TRUE(serverrules::factsOf(server.library, theirs, false).types.contains("Land"));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    game->recomputeStatics(ges);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    EXPECT_TRUE(theirs->getPT().isEmpty());
}

TEST_F(AnimateTest, AnimateAllPermanentCoversEveryBattlefieldAndKeepsPastTheTurn)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Meadow", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Meadow", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Rally Forever", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    game->recomputeStatics(ges);
    EXPECT_EQ(mine->getPT(), QString("1/1"));
    EXPECT_EQ(theirs->getPT(), QString("1/1"));
    game->setActivePlayer(1);
    EXPECT_EQ(game->getEotBuffs().size(), 2);
    EXPECT_EQ(mine->getPT(), QString("1/1"));
    EXPECT_EQ(theirs->getPT(), QString("1/1"));
}

TEST_F(AnimateTest, LicidBecomesAnAuraAttachesAndLosesItsAbility)
{
    startGame();
    Server_Card *licid = put(players[0], "Test Licid", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_TRUE(licid && bear);
    EXPECT_TRUE(serverrules::factsOf(server.library, licid, true).types.contains("Creature"));
    EXPECT_EQ(licid->getParentCard(), nullptr);

    Command_ActivateAbility cmd;
    cmd.set_card_id(licid->getId());
    cmd.set_ability_index(0);
    ResponseContainer rc(0);
    GameEventStorage activated;
    ASSERT_EQ(players[0]->cmdActivateAbility(cmd, rc, activated), Response::RespOk);
    Server_Card *ability = players[0]->getZones().value(ZoneNames::STACK)->getCards().last();
    ASSERT_EQ(arrow(players[0], ability, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], ability, ges), Response::RespOk) << refusalOf(ges).toStdString();

    rules::CardFacts facts = serverrules::factsOf(server.library, licid, true);
    EXPECT_TRUE(facts.types.contains("Enchantment"));
    EXPECT_TRUE(facts.types.contains("Aura"));
    EXPECT_FALSE(facts.types.contains("Creature"));
    EXPECT_EQ(licid->getParentCard(), bear);
    EXPECT_TRUE(serverrules::factsOf(server.library, bear, true).keywords.contains("Flanking"));
    // The cost to end the animation early is kept on the buff (paying it is by hand).
    ASSERT_FALSE(game->getEotBuffs().isEmpty());
    EXPECT_EQ(game->getEotBuffs().first().revertCost, QString("G"));

    // The ability that made the Aura is gone while the Aura stands.
    Command_ActivateAbility again;
    again.set_card_id(licid->getId());
    again.set_ability_index(0);
    ResponseContainer rc2(0);
    GameEventStorage refused;
    EXPECT_NE(players[0]->cmdActivateAbility(again, rc2, refused), Response::RespOk);

    // One undo takes the animation and the attach back.
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(licid->getParentCard(), nullptr);
    facts = serverrules::factsOf(server.library, licid, true);
    EXPECT_TRUE(facts.types.contains("Creature"));
    EXPECT_FALSE(facts.types.contains("Aura"));
}

} // namespace

// CONT-GRANTS-4: RemoveLandTypes$, AddAllCreatureTypes$ and Types$ ChosenType ride the same EndOfTurnBuff as the other
// type changes, so the turn end drops them and undo takes them back; the buffs are server state shown through
// ServerInfo_Card.eot_buffs on reconnect.
TEST_F(AnimateTest, RemoveLandTypesReplacesALandTypeUntilTheTurnEndsAndUndoTakesItBack)
{
    startGame();
    Server_Card *forest = put(players[0], "Test Forest", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Terra", ZoneNames::STACK);
    ASSERT_TRUE(forest && spell);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    rules::CardFacts facts = serverrules::factsOf(server.library, forest, true);
    EXPECT_TRUE(facts.types.contains("Swamp"));
    EXPECT_FALSE(facts.types.contains("Forest"));
    EXPECT_TRUE(facts.types.contains("Land"));
    ServerInfo_Card info;
    forest->getInfo(&info);
    EXPECT_NE(QString::fromStdString(info.eot_buffs()).indexOf("Swamp"), -1); // what a reconnecting client sees
    game->setActivePlayer(1);
    facts = serverrules::factsOf(server.library, forest, true);
    EXPECT_TRUE(facts.types.contains("Forest"));
    EXPECT_FALSE(facts.types.contains("Swamp"));

    game->setActivePlayer(0);
    Server_Card *spell2 = put(players[0], "Test Terra", ZoneNames::STACK);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], spell2, ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    facts = serverrules::factsOf(server.library, forest, true);
    EXPECT_TRUE(facts.types.contains("Forest"));
    EXPECT_FALSE(facts.types.contains("Swamp"));
}

TEST_F(AnimateTest, AddAllCreatureTypesMakesACreatureEveryCreatureTypeUntilTheTurnEnds)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Prism", ZoneNames::STACK);
    ASSERT_TRUE(bear && theirs && spell);
    EXPECT_FALSE(serverrules::factsOf(server.library, bear, true).changeling);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(serverrules::factsOf(server.library, bear, true).changeling);
    EXPECT_FALSE(serverrules::factsOf(server.library, theirs, false).changeling); // Creature.YouCtrl only
    EXPECT_TRUE(game->eotAllCreatureTypesOf(0, bear->getId()));
    ServerInfo_Card info;
    bear->getInfo(&info);
    EXPECT_NE(QString::fromStdString(info.eot_buffs()).indexOf("every creature type"), -1);
    game->setActivePlayer(1);
    EXPECT_FALSE(serverrules::factsOf(server.library, bear, true).changeling);

    game->setActivePlayer(0);
    Server_Card *spell2 = put(players[0], "Test Prism", ZoneNames::STACK);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], spell2, ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    EXPECT_FALSE(serverrules::factsOf(server.library, bear, true).changeling);
}

// Timestamp order (CR 613.7): a later "loses all creature types" undoes an earlier "is every creature type", and a
// permanent that is not a creature is no creature type at all.
TEST_F(AnimateTest, ALaterCreatureTypeRemovalWinsOverAddAllCreatureTypes)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *forest = put(players[0], "Test Forest", ZoneNames::TABLE);
    ASSERT_TRUE(bear && forest);
    EndOfTurnBuff all;
    all.targetPlayerId = 0;
    all.targetCardId = bear->getId();
    all.allCreatureTypes = true;
    game->addEotBuffs({all});
    EXPECT_TRUE(serverrules::factsOf(server.library, bear, true).changeling);
    EndOfTurnBuff lose;
    lose.targetPlayerId = 0;
    lose.targetCardId = bear->getId();
    lose.removeCreatureTypes = true;
    game->addEotBuffs({lose});
    EXPECT_FALSE(game->eotAllCreatureTypesOf(0, bear->getId()));
    EXPECT_FALSE(serverrules::factsOf(server.library, bear, true).changeling);
    game->addEotBuffs({all}); // and a still later one gives them back
    EXPECT_TRUE(serverrules::factsOf(server.library, bear, true).changeling);

    EndOfTurnBuff land = all;
    land.targetCardId = forest->getId();
    game->addEotBuffs({land});
    EXPECT_FALSE(serverrules::factsOf(server.library, forest, true).changeling);
}

// t8-766: `TokenTypes$ ChosenType | TokenColors$ ChosenColor` make a token of the type and colour the host chose.
TEST_F(AnimateTest, TokenTakesTheHostsChosenTypeAndColorAndUndoRemovesIt)
{
    startGame();
    Server_Card *maker = put(players[0], "Test Hatchery", ZoneNames::TABLE);
    ASSERT_NE(maker, nullptr);
    GameEventStorage none;
    // No choice made: the link is refused and nothing is created.
    EXPECT_NE(activateAndResolve(players[0], maker, 0, none), Response::RespOk) << refusalOf(none).toStdString();
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::TABLE)->getCards().size(), 1);

    maker->setChosenType("Elf");
    maker->setChosenColor("Green");
    GameEventStorage ges;
    ASSERT_EQ(activateAndResolve(players[0], maker, 0, ges), Response::RespOk) << refusalOf(ges).toStdString();
    const QList<Server_Card *> cards = players[0]->getZones().value(ZoneNames::TABLE)->getCards();
    Server_Card *token = nullptr;
    for (Server_Card *c : cards) {
        token = c != maker ? c : token;
    }
    ASSERT_NE(token, nullptr);
    EXPECT_EQ(token->getColor(), QString("g"));
    EXPECT_TRUE(token->getTokenTypes().contains("Elf")) << token->getTokenTypes().toStdString();
    EXPECT_TRUE(token->getTokenTypes().contains("Creature"));
    EXPECT_EQ(token->getPT(), QString("3/3"));
    // The rules engine reads the chosen type and colour, not only the script's own (colourless, typeless) face.
    const rules::CardFacts facts = serverrules::factsOf(server.library, token, true);
    EXPECT_TRUE(facts.types.contains("Elf")) << facts.types.join(' ').toStdString();
    EXPECT_TRUE(facts.types.contains("Creature"));
    EXPECT_TRUE(facts.colorsKnown);
    EXPECT_EQ(facts.colors, QStringList{"Green"});
    const rules::CardFacts planned =
        effectsupport::plannedTokenFacts(server.library, "chosen_test", true, false, QString(), "Elf", "g");
    EXPECT_TRUE(planned.types.contains("Elf"));
    EXPECT_EQ(planned.colors, QStringList{"Green"});
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::TABLE)->getCards().size(), 1);
}

TEST_F(AnimateTest, ChosenTypeBecomesTheTypeTheSourceChoseAndUndoRestoresBoth)
{
    startGame();
    Server_Card *mimic = put(players[0], "Test Mimic", ZoneNames::TABLE);
    ASSERT_NE(mimic, nullptr);
    EXPECT_TRUE(serverrules::factsOf(server.library, mimic, true).types.contains("Bear"));
    GameEventStorage ges;
    ASSERT_EQ(activateAndResolve(players[0], mimic, 0, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(mimic->getChosenType(), QString("Elf"));
    rules::CardFacts facts = serverrules::factsOf(server.library, mimic, true);
    EXPECT_TRUE(facts.types.contains("Elf"));
    EXPECT_FALSE(facts.types.contains("Bear")); // RemoveCreatureTypes$
    EXPECT_TRUE(facts.types.contains("Creature"));
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    EXPECT_EQ(game->getEotBuffs().first().addTypes, QStringList{"Elf"});
    EXPECT_FALSE(game->getEotBuffs().first().chosenType); // the stored buff carries the type, not the flag

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    EXPECT_TRUE(mimic->getChosenType().isEmpty());
    facts = serverrules::factsOf(server.library, mimic, true);
    EXPECT_TRUE(facts.types.contains("Bear"));
    EXPECT_FALSE(facts.types.contains("Elf"));

    GameEventStorage ges2;
    ASSERT_EQ(activateAndResolve(players[0], mimic, 0, ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    game->setActivePlayer(1);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    EXPECT_TRUE(serverrules::factsOf(server.library, mimic, true).types.contains("Bear"));
}

TEST_F(AnimateTest, PowerAndToughnessReadTheTargetsManaValueAsItResolves)
{
    startGame();
    Server_Card *schemer = put(players[0], "Test Schemer", ZoneNames::TABLE);
    Server_Card *shrine = put(players[0], "Test Shrine", ZoneNames::TABLE);
    ASSERT_NE(schemer, nullptr);
    ASSERT_NE(shrine, nullptr);
    Command_ActivateAbility cmd;
    cmd.set_card_id(schemer->getId());
    cmd.set_ability_index(0);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdActivateAbility(cmd, rc, ges), Response::RespOk) << refusalOf(ges).toStdString();
    Server_Card *ability = players[0]->getZones().value(ZoneNames::STACK)->getCards().last();
    ASSERT_EQ(arrow(players[0], ability, shrine), Response::RespOk);
    ASSERT_EQ(resolve(players[0], ability, ges), Response::RespOk) << refusalOf(ges).toStdString();
    game->recomputeStatics(ges);
    EXPECT_TRUE(serverrules::factsOf(server.library, shrine, true).types.contains("Creature"));
    EXPECT_EQ(shrine->getPT(), QString("4/4"));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    EXPECT_FALSE(serverrules::factsOf(server.library, shrine, true).types.contains("Creature"));
}

TEST(AnimateSpecTargetPt, NeedsATargetToRead)
{
    const QMap<QString, QString> svars{{"X", "Targeted$CardManaCost"}, {"Y", "ParentTargeted$CardManaCost"}};
    const auto unavailable = [&svars](const char *line) {
        return rules::AnimateSpec::parse(rules::ScriptAbility::parse(line), svars).targetPtUnavailable();
    };
    EXPECT_FALSE(unavailable("AB$ Animate | ValidTgts$ Enchantment | Power$ X | Toughness$ X"));
    EXPECT_FALSE(unavailable("DB$ Animate | Defined$ Targeted | Power$ Y | Toughness$ Y"));
    EXPECT_TRUE(unavailable("AB$ Animate | Defined$ Self | Power$ X | Toughness$ X"));
    EXPECT_TRUE(unavailable("SP$ AnimateAll | ValidCards$ Land | Power$ X | Toughness$ X"));
    EXPECT_TRUE(unavailable("DB$ Animate | ValidTgts$ Land | Power$ Y | Toughness$ Y"));
}

TEST(AnimateSpecChosenType, ParsesTheThreeShapes)
{
    const QMap<QString, QString> none;
    const rules::AnimateSpec chosen = rules::AnimateSpec::parse(
        rules::ScriptAbility::parse("DB$ Animate | Types$ ChosenType | RemoveLandTypes$ True"), none);
    EXPECT_TRUE(chosen.isSupported());
    EXPECT_TRUE(chosen.chosenType);
    EXPECT_TRUE(chosen.removeLandTypes);
    const rules::AnimateSpec all = rules::AnimateSpec::parse(
        rules::ScriptAbility::parse(
            "AB$ AnimateAll | Cost$ X | Power$ 1 | Toughness$ 1 | AddAllCreatureTypes$ True | ValidCards$ Creature"),
        none);
    EXPECT_TRUE(all.addAllCreatureTypes);
    EXPECT_FALSE(rules::AnimateSpec::parse(rules::ScriptAbility::parse("DB$ Animate | RemoveLandTypes$ Maybe"), none)
                     .isSupported());
    QStringList types{"Land", "Forest", "Mountain"};
    rules::applyTypeChange(types, false, false, false, {"Swamp"}, true);
    EXPECT_EQ(types, (QStringList{"Land", "Swamp"}));
}

TEST_F(AnimateTest, RealCardTurnsAnArtifactIntoAColouredCreatureUntilTheTurnEndsAndUndoTakesItBack)
{
    if (realScript("a/azorius_keyrune.txt").isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    Server_Card *pit = put(players[0], "Azorius Keyrune", ZoneNames::TABLE);
    ASSERT_NE(pit, nullptr);
    EXPECT_FALSE(serverrules::factsOf(server.library, pit, true).types.contains("Creature"));
    EXPECT_TRUE(serverrules::factsOf(server.library, pit, true).colors.isEmpty());
    GameEventStorage ges;
    ASSERT_EQ(activateAndResolve(players[0], pit, 1, ges), Response::RespOk) << refusalOf(ges).toStdString();
    game->recomputeStatics(ges);
    rules::CardFacts facts = serverrules::factsOf(server.library, pit, true);
    EXPECT_TRUE(facts.types.contains("Creature"));
    EXPECT_TRUE(facts.types.contains("Artifact")); // layer 4 added Creature and Bird; it is still an artifact
    EXPECT_TRUE(facts.types.contains("Bird"));
    EXPECT_TRUE(facts.colorsKnown);
    EXPECT_EQ(facts.colors, (QStringList{"White", "Blue"})); // layer 5 set the colours
    EXPECT_NE(game->eotSummaryOf(0, pit->getId()).indexOf("White Blue"), -1);
    ServerInfo_Card info;
    pit->getInfo(&info);
    EXPECT_NE(QString::fromStdString(info.eot_buffs()).indexOf("becomes White Blue"), -1);
    EXPECT_EQ(pit->getPT(), QString("2/2"));

    // The effect ends with the turn.
    game->setActivePlayer(1);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    facts = serverrules::factsOf(server.library, pit, true);
    EXPECT_FALSE(facts.types.contains("Creature"));
    EXPECT_TRUE(facts.colors.isEmpty());
    EXPECT_TRUE(QString::fromStdString([&] {
                    ServerInfo_Card i;
                    pit->getInfo(&i);
                    return i.eot_buffs();
                }())
                    .isEmpty());

    // Undo takes a fresh resolve back.
    game->setActivePlayer(0);
    GameEventStorage ges2;
    ASSERT_EQ(activateAndResolve(players[0], pit, 1, ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    facts = serverrules::factsOf(server.library, pit, true);
    EXPECT_FALSE(facts.types.contains("Creature"));
    EXPECT_TRUE(facts.colors.isEmpty());
}

TEST_F(AnimateTest, RealCardTargetCreatureLosesItsCreatureTypesUntilTheTurnEnds)
{
    if (realScript("a/amoeboid_changeling.txt").isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    Server_Card *changeling = put(players[0], "Amoeboid Changeling", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(changeling, nullptr);
    ASSERT_NE(bear, nullptr);
    EXPECT_TRUE(serverrules::factsOf(server.library, bear, false).types.contains("Bear"));

    // Ability 1: "Target creature loses all creature types" (RemoveCreatureTypes$, Types$ Creature).
    const auto run = [&](GameEventStorage &ges) {
        Command_ActivateAbility cmd;
        cmd.set_card_id(changeling->getId());
        cmd.set_ability_index(1);
        ResponseContainer rc(0);
        EXPECT_EQ(players[0]->cmdActivateAbility(cmd, rc, ges), Response::RespOk) << refusalOf(ges).toStdString();
        Server_Card *token = players[0]->getZones().value(ZoneNames::STACK)->getCards().last();
        EXPECT_EQ(arrow(players[0], token, bear), Response::RespOk);
        return resolve(players[0], token, ges);
    };
    GameEventStorage ges;
    ASSERT_EQ(run(ges), Response::RespOk) << refusalOf(ges).toStdString();
    rules::CardFacts facts = serverrules::factsOf(server.library, bear, false);
    EXPECT_TRUE(facts.types.contains("Creature"));
    EXPECT_FALSE(facts.types.contains("Bear")); // layer 4: the creature subtype is gone
    ServerInfo_Card info;
    bear->getInfo(&info);
    EXPECT_NE(QString::fromStdString(info.eot_buffs()).indexOf("loses its subtypes"), -1);

    // It ends with the turn.
    game->setActivePlayer(1);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    EXPECT_TRUE(serverrules::factsOf(server.library, bear, false).types.contains("Bear"));

    // Undo takes a fresh resolve back.
    game->setActivePlayer(0);
    changeling->setTapped(false);
    GameEventStorage ges2;
    ASSERT_EQ(run(ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    EXPECT_FALSE(serverrules::factsOf(server.library, bear, false).types.contains("Bear"));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(serverrules::factsOf(server.library, bear, false).types.contains("Bear"));

    // The permanent leaving the battlefield sheds the change.
    changeling->setTapped(false);
    GameEventStorage ges3;
    ASSERT_EQ(run(ges3), Response::RespOk);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    Server_CardZone *table = players[1]->getZones().value(ZoneNames::TABLE);
    CardToMove move;
    move.set_card_id(bear->getId());
    GameEventStorage ges4;
    ASSERT_EQ(players[1]->moveCard(ges4, table, {&move}, players[1]->getZones().value(ZoneNames::HAND), 0, 0),
              Response::RespOk);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST_F(AnimateTest, ApplyTypeChangeKeepsSupertypesAndDropsSubtypesOfRemovedTypes)
{
    QStringList types{"Legendary", "Creature", "Elf", "Land", "Forest"};
    rules::applyTypeChange(types, true, false, false, {"Artifact", "Golem"});
    EXPECT_EQ(types, (QStringList{"Legendary", "Artifact", "Golem"}));
    types = {"Creature", "Elf", "Land", "Forest"};
    rules::applyTypeChange(types, false, false, true, {}); // RemoveCreatureTypes: the land type stays
    EXPECT_EQ(types, (QStringList{"Creature", "Land", "Forest"}));
    types = {"Creature", "Elf", "Land", "Forest"};
    rules::applyTypeChange(types, false, true, false, {});
    EXPECT_EQ(types, (QStringList{"Creature", "Land"}));
}

TEST_F(AnimateTest, StaticSetColorAppliesInFactsOf)
{
    startGame();
    const QStringList allFive{QStringLiteral("White"), QStringLiteral("Blue"), QStringLiteral("Black"),
                              QStringLiteral("Red"), QStringLiteral("Green")};

    // CharacteristicDefining$ True | EffectZone$ All applies in Hand, Stack (spellFactsOf), and Battlefield.
    Server_Card *cda = put(players[0], "Test Color CDA", ZoneNames::HAND);
    EXPECT_EQ(serverrules::factsOf(server.library, cda, true).colors, allFive);
    EXPECT_EQ(serverrules::spellFactsOf(server.library, cda, true).colors, allFive);
    CardToMove toStack;
    toStack.set_card_id(cda->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, players[0]->getZones().value(ZoneNames::HAND), {&toStack},
                                   players[0]->getZones().value(ZoneNames::STACK), 0, 0),
              Response::RespOk);
    EXPECT_EQ(serverrules::spellFactsOf(server.library, cda, true).colors, allFive);
    EXPECT_EQ(serverrules::factsOf(server.library, cda, true).colors, allFive);
    CardToMove toTable;
    toTable.set_card_id(cda->getId());
    ASSERT_EQ(players[0]->moveCard(ges, players[0]->getZones().value(ZoneNames::STACK), {&toTable},
                                   players[0]->getZones().value(ZoneNames::TABLE), 0, 0),
              Response::RespOk);
    EXPECT_EQ(serverrules::factsOf(server.library, cda, true).colors, allFive);

    // Gated SetColor$ applies only once its IsPresent$ condition is met.
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *gated = put(players[0], "Test Color Gated", ZoneNames::TABLE);
    EXPECT_EQ(serverrules::factsOf(server.library, bear, true).colors, QStringList{QStringLiteral("Green")});

    Server_Card *pair = put(players[0], "Test Color Pair", ZoneNames::TABLE);
    EXPECT_EQ(serverrules::factsOf(server.library, bear, true).colors,
              (QStringList{QStringLiteral("Blue"), QStringLiteral("Red")}));
    Q_UNUSED(gated);
    Q_UNUSED(pair);

    // Later-timestamp Animate (eotApplyColors) overrides SetColor$ statics.
    Server_Card *anim = put(players[0], "Test Color Anim", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], anim, bear), Response::RespOk);
    ASSERT_EQ(resolve(players[0], anim, ges), Response::RespOk);
    EXPECT_EQ(serverrules::factsOf(server.library, bear, true).colors, QStringList{QStringLiteral("Red")});

    Server_Card *chosen = put(players[0], "Test Color Chosen", ZoneNames::TABLE);
    chosen->setChosenColor(QStringLiteral("White"));
    EXPECT_EQ(serverrules::factsOf(server.library, chosen, true).colors, QStringList{QStringLiteral("White")});

    Server_Card *bleach = put(players[0], "Test Color Bleach", ZoneNames::TABLE);
    const rules::CardFacts bleached = serverrules::factsOf(server.library, chosen, true);
    EXPECT_TRUE(bleached.colorsKnown);
    EXPECT_TRUE(bleached.colors.isEmpty());
    Q_UNUSED(bleach);
}

// T8-761 / CR 113.6b: a non-defining `EffectZone$ All` SetColor on the card itself holds in every zone.
TEST_F(AnimateTest, SelfSetColorHostedFromAllZonesAppliesOffTheBattlefield)
{
    startGame();
    const QStringList allFive{QStringLiteral("White"), QStringLiteral("Blue"), QStringLiteral("Black"),
                              QStringLiteral("Red"), QStringLiteral("Green")};
    Server_Card *card = put(players[0], "Test Color All Zones", ZoneNames::HAND);
    EXPECT_EQ(serverrules::factsOf(server.library, card, true).colors, allFive);
    EXPECT_EQ(serverrules::spellFactsOf(server.library, card, true).colors, allFive);
    CardToMove toStack;
    toStack.set_card_id(card->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, players[0]->getZones().value(ZoneNames::HAND), {&toStack},
                                   players[0]->getZones().value(ZoneNames::STACK), 0, 0),
              Response::RespOk);
    EXPECT_EQ(serverrules::spellFactsOf(server.library, card, true).colors, allFive);
    EXPECT_EQ(serverrules::factsOf(server.library, card, true).colors, allFive);
    CardToMove toTable;
    toTable.set_card_id(card->getId());
    ASSERT_EQ(players[0]->moveCard(ges, players[0]->getZones().value(ZoneNames::STACK), {&toTable},
                                   players[0]->getZones().value(ZoneNames::TABLE), 0, 0),
              Response::RespOk);
    EXPECT_EQ(serverrules::factsOf(server.library, card, true).colors, allFive);
}

TEST_F(AnimateTest, AnimatedEnchantmentCanAttackAndBlockAndUnanimatedCannot)
{
    startGame();
    Server_Card *schemer = put(players[0], "Test Schemer", ZoneNames::TABLE);
    Server_Card *shrine = put(players[0], "Test Shrine", ZoneNames::TABLE);
    Server_Card *oppSchemer = put(players[1], "Test Schemer", ZoneNames::TABLE);
    Server_Card *oppShrine = put(players[1], "Test Shrine", ZoneNames::TABLE);
    ASSERT_NE(schemer, nullptr);
    ASSERT_NE(shrine, nullptr);
    ASSERT_NE(oppSchemer, nullptr);
    ASSERT_NE(oppShrine, nullptr);
    shrine->setSummoningSick(false);
    oppShrine->setSummoningSick(false);

    constexpr int kDeclareAttackers = 5;
    constexpr int kDeclareBlockers = 6;

    const auto combatNoticeReason = [](const GameEventStorage &ges) {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return QString();
    };
    const auto declareAttack = [](Server_Player *player, const Server_Card *card, int defender, GameEventStorage &ges) {
        Command_DeclareAttacker cmd;
        cmd.set_card_id(card->getId());
        cmd.set_defender_player_id(defender);
        ResponseContainer rc(0);
        return player->cmdDeclareAttacker(cmd, rc, ges);
    };
    const auto declareBlock = [](Server_Player *player, const Server_Card *card, int attackerPlayer,
                                 const Server_Card *attacker, GameEventStorage &ges) {
        Command_DeclareBlocker cmd;
        cmd.set_card_id(card->getId());
        cmd.set_attacker_player_id(attackerPlayer);
        cmd.set_attacker_card_id(attacker->getId());
        ResponseContainer rc(0);
        return player->cmdDeclareBlocker(cmd, rc, ges);
    };
    const auto animate = [&](Server_Player *player, Server_Card *source, Server_Card *target) {
        Command_ActivateAbility cmd;
        cmd.set_card_id(source->getId());
        cmd.set_ability_index(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->cmdActivateAbility(cmd, rc, ges), Response::RespOk) << refusalOf(ges).toStdString();
        Server_Card *ability = player->getZones().value(ZoneNames::STACK)->getCards().last();
        EXPECT_EQ(arrow(player, ability, target), Response::RespOk);
        EXPECT_EQ(resolve(player, ability, ges), Response::RespOk) << refusalOf(ges).toStdString();
        game->recomputeStatics(ges);
    };

    // Before animation: attacking with an ordinary enchantment is refused because it is not a creature.
    game->setActivePhase(kDeclareAttackers);
    {
        GameEventStorage ges;
        EXPECT_NE(declareAttack(players[0], shrine, 1, ges), Response::RespOk);
        EXPECT_NE(combatNoticeReason(ges).indexOf(QLatin1String("is not a creature")), -1)
            << combatNoticeReason(ges).toStdString();
    }

    // Animate both shrines via Test Schemer; both can now attack and block as 4/4 creatures.
    game->setActivePhase(4); // main phase 1
    animate(players[0], schemer, shrine);
    animate(players[1], oppSchemer, oppShrine);

    game->setActivePhase(kDeclareAttackers);
    {
        GameEventStorage ges;
        ASSERT_EQ(declareAttack(players[0], shrine, 1, ges), Response::RespOk) << combatNoticeReason(ges).toStdString();
        Command_ConfirmCombat confirm;
        confirm.set_step(Command_ConfirmCombat::ATTACKERS);
        ResponseContainer rc(0);
        ASSERT_EQ(players[0]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk)
            << combatNoticeReason(ges).toStdString();
    }

    game->setActivePhase(kDeclareBlockers);
    {
        GameEventStorage ges;
        ASSERT_EQ(declareBlock(players[1], oppShrine, 0, shrine, ges), Response::RespOk)
            << combatNoticeReason(ges).toStdString();
    }

    // Undo removes both animations; declaring shrine as an attacker is refused again once combat resets.
    game->setActivePhase(9); // main phase 2 ends combat and clears attackersConfirmed
    ASSERT_EQ(undoResolve(players[1]), Response::RespOk);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    shrine->setTapped(false);
    game->setActivePhase(kDeclareAttackers);
    {
        GameEventStorage ges;
        EXPECT_NE(declareAttack(players[0], shrine, 1, ges), Response::RespOk);
        EXPECT_NE(combatNoticeReason(ges).indexOf(QLatin1String("is not a creature")), -1)
            << combatNoticeReason(ges).toStdString();
    }
}

TEST_F(AnimateTest, ExchangePowerSupportCheck)
{
    using rules::ScriptAbility;
    const auto reasons = [](const char *line) {
        return rules::checkAbilityLink(ScriptAbility::parse(line), false, nullptr);
    };
    EXPECT_TRUE(
        reasons("SP$ ExchangePower | ValidTgts$ Creature | Defined$ Self | Duration$ UntilEndOfCombat").isEmpty());
    // Shapes the server can't run stay refused.
    EXPECT_TRUE(reasons("SP$ ExchangePower | ValidTgts$ Creature | Defined$ Self | Duration$ UntilEndOfCombat | "
                        "TargetMin$ 2 | TargetMax$ 2")
                    .contains(QStringLiteral("param:ExchangePower.TargetMin")));
    EXPECT_TRUE(reasons("SP$ ExchangePower | ValidTgts$ Creature | Defined$ Self | Duration$ Perpetual")
                    .contains(QStringLiteral("param:ExchangePower.Duration")));
    EXPECT_TRUE(reasons("SP$ ExchangePower | ValidTgts$ Creature | Defined$ Self | Duration$ UntilEndOfCombat | "
                        "BasePower$ True")
                    .contains(QStringLiteral("param:ExchangePower.BasePower")));
    EXPECT_TRUE(reasons("SP$ ExchangePower | ValidTgts$ Creature | Duration$ UntilEndOfCombat")
                    .contains(QStringLiteral("param:ExchangePower.Defined")));
}

TEST_F(AnimateTest, ExchangePowerSwapsPowersAndUndoRestores)
{
    startGame();
    Server_Card *golem = put(players[0], "Test Mirror", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(golem, nullptr);
    ASSERT_NE(bear, nullptr);
    GameEventStorage ges;
    Command_ActivateAbility cmd;
    cmd.set_card_id(golem->getId());
    cmd.set_ability_index(0);
    ResponseContainer rc(0);
    ASSERT_EQ(players[0]->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
    Server_Card *spell = players[0]->getZones().value(ZoneNames::STACK)->getCards().last();
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    game->recomputeStatics(ges);
    EXPECT_EQ(golem->getPT(), QStringLiteral("2/1"));
    EXPECT_EQ(bear->getPT(), QStringLiteral("1/2"));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    game->recomputeStatics(ges);
    EXPECT_EQ(golem->getPT(), QStringLiteral("1/1"));
    EXPECT_EQ(bear->getPT(), QStringLiteral("2/2"));
}

TEST_F(AnimateTest, AnimateAllInHandPerpetuallyHoldsTheCostReductionOnTheCardObject)
{
    startGame();
    Server_Card *inHand = put(players[0], "Test Bear", ZoneNames::HAND);
    Server_Card *onTable = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::HAND);
    Server_Card *spell = put(players[0], "Test Hand Rally", ZoneNames::STACK);
    ASSERT_NE(inHand, nullptr);
    ASSERT_NE(onTable, nullptr);
    ASSERT_NE(theirs, nullptr);
    GameEventStorage ges;
    const Response::ResponseCode code = resolve(players[0], spell, ges);
    ASSERT_TRUE(code == Response::RespOk) << "code " << int(code) << " refusal: " << refusalOf(ges).toStdString();
    // Only the caster's own cards in hand: not the battlefield one, not the opponent's hand card.
    bool heldInHand = false;
    for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
        EXPECT_EQ(buff.duration.kind, serverrules::Duration::Kind::Perpetual);
        EXPECT_EQ(buff.addStatics, QStringList{"ReduceCost"});
        EXPECT_NE(buff.duration.card.data(), onTable);
        EXPECT_NE(buff.duration.card.data(), theirs);
        heldInHand = heldInHand || buff.duration.card.data() == inHand;
    }
    EXPECT_TRUE(heldInHand);
    const qsizetype held = game->getEotBuffs().size();
    game->recomputeStatics(ges);
    EXPECT_EQ(game->getEotBuffs().size(), held); // nothing here ends with the turn or the zone
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST_F(AnimateTest, AnimateAllInHandWithNoMatchingCardResolvesAsNoOp)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Hand Rally", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    const Response::ResponseCode code = resolve(players[0], spell, ges);
    EXPECT_EQ(code, Response::RespOk) << "refusal: " << refusalOf(ges).toStdString();
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST_F(AnimateTest, AnimateAllWithNoMatchingPermanentResolvesAsNoOp)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Prism", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(refusalOf(ges).isEmpty());
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST_F(AnimateTest, AnimateAllWithUnknownMatchStillRefuses)
{
    EXPECT_TRUE(rules::checkAbilityLink(rules::ScriptAbility::parse(
                                            "SP$ AnimateAll | ValidCards$ Creature.kicked | Power$ 1 | Toughness$ 1"),
                                        false, nullptr)
                    .isEmpty());
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Unknown Rally", ZoneNames::STACK);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_NE(refusalOf(ges).indexOf(QStringLiteral("can't tell whether Test Bear matches")), -1)
        << refusalOf(ges).toStdString();
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST_F(AnimateTest, ManaLinkBeforeEmptyAnimateAllStillResolves)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Mana Rally", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(refusalOf(ges).isEmpty());
    EXPECT_EQ(pool(players[0], "r"), 1);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST_F(AnimateTest, RealDragonrageWithNoAttackersResolvesAsNoOp)
{
    if (realScript("d/dragonrage.txt").isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    Server_Card *spell = put(players[0], "Dragonrage", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(refusalOf(ges).isEmpty());
    // X is 0 with no attackers, so the Mana link adds nothing and the AnimateAll has no permanent to change.
    EXPECT_EQ(pool(players[0], "r"), 0);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST_F(AnimateTest, RealCyberdriveAwakenerEnteringWithNoMatchingArtifactResolvesAsNoOp)
{
    if (realScript("c/cyberdrive_awakener.txt").isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    Server_Card *awakener = put(players[0], "Cyberdrive Awakener", ZoneNames::HAND);
    ASSERT_NE(awakener, nullptr);
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_MoveCard::ext);
    cmd->set_start_player_id(players[0]->getPlayerId());
    cmd->set_start_zone(ZoneNames::HAND);
    cmd->mutable_cards_to_move()->add_card()->set_card_id(awakener->getId());
    cmd->set_target_player_id(players[0]->getPlayerId());
    cmd->set_target_zone(ZoneNames::TABLE);
    cmd->set_x(0);
    cmd->set_y(0);
    ResponseContainer rc(0);
    GameEventStorage enterGes;
    ASSERT_EQ(players[0]->processGameCommand(command, rc, enterGes), Response::RespOk);
    QList<Server_Card *> offers;
    for (Server_Card *card : players[0]->getZones().value(ZoneNames::STACK)->getCards()) {
        if (card->isOfferedTrigger()) {
            offers.append(card);
        }
    }
    ASSERT_EQ(offers.size(), 1);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], offers.first(), ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(refusalOf(ges).isEmpty());
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}
