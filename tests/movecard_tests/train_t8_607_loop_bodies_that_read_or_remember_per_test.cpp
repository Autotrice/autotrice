/** @file train_t8_607_loop_bodies_that_read_or_remember_per_test.cpp
 *  @brief A card pass that makes a token and fights it against the pass's creature: each pass's Beast fights its own
 *         creature, and one undo removes the tokens and the damage.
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
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/repeat_each.h>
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
    {"wall", "Name:Test Wall\nManaCost:1 G\nTypes:Creature Wall\nPT:0/9\n"},
    {"doubler", "Name:Test Doubler\nManaCost:3 G\nTypes:Enchantment\nR:Event$ CreateToken | ActiveZones$ Battlefield | "
                "ValidToken$ Card.YouCtrl | ReplaceWith$ DoubleToken | EffectOnly$ True\n"
                "SVar:DoubleToken:DB$ ReplaceToken | Type$ Amount\n"},
    {"anthem", "Name:Test Anthem\nManaCost:2 W\nTypes:Enchantment\n"
               "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1 | AddToughness$ 1\n"},
    {"flyer", "Name:Test Flyer Anthem\nManaCost:2 W\nTypes:Enchantment\n"
              "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ Flying\n"},
    {"oppflyer", "Name:Test Opposing Flyer Anthem\nManaCost:2 W\nTypes:Enchantment\n"
                 "S:Mode$ Continuous | Affected$ Creature.OppCtrl | AddKeyword$ Flying\n"},
    {"shieldwall", "Name:Test Shield Wall\nManaCost:1 G\nTypes:Creature Wall\nPT:0/9\n"
                   "K:Prevent all damage that would be dealt to CARDNAME.\n"},
    {"oppdeath", "Name:Test Opposing Lifelink Anthem\nManaCost:2 W\nTypes:Enchantment\n"
                 "S:Mode$ Continuous | Affected$ Creature.OppCtrl | AddKeyword$ Lifelink\n"},
    {"mydeath", "Name:Test Lifelink Anthem\nManaCost:2 W\nTypes:Enchantment\n"
                "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ Flying & Lifelink\n"},
    {"srcfog", "Name:Test Source Fog\nManaCost:1 G\nTypes:Creature Wall\nPT:2/9\n"
               "K:Prevent all damage that would be dealt by CARDNAME.\n"},
    {"probear", "Name:Test Pro Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\nK:Protection from red\n"},
    {"dragonlink", "Name:Test Dragon Lifelink Anthem\nManaCost:2 W\nTypes:Enchantment\n"
                   "S:Mode$ Continuous | Affected$ Creature.Dragon | AddKeyword$ Lifelink\n"},
    {"dragonpt", "Name:Test Dragon P/T Anthem\nManaCost:2 W\nTypes:Enchantment\n"
                 "S:Mode$ Continuous | Affected$ Creature.Dragon | AddPower$ 2 | AddToughness$ 2\n"},
    {"opppt", "Name:Test Opposing P/T Anthem\nManaCost:2 W\nTypes:Enchantment\n"
              "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 2 | AddToughness$ 2\n"},
    {"giant", "Name:Test Giant\nManaCost:5 G\nTypes:Creature Giant\nPT:6/6\n"},
    {"brute", "Name:Test Brute\nManaCost:3 G\nTypes:Creature Brute\nPT:3/5\n"},
    {"ogre", "Name:Test Ogre\nManaCost:3 G\nTypes:Creature Ogre\nPT:4/4\n"},
    {"dmgdoubler", "Name:Test Damage Doubler\nManaCost:2 R\nTypes:Artifact\n"
                   "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Permanent,Player | "
                   "ReplaceWith$ DmgTwice\n"
                   "SVar:DmgTwice:DB$ ReplaceEffect | VarName$ DamageAmount | VarValue$ X\n"
                   "SVar:X:ReplaceCount$DamageAmount/Twice\n"},
    {"fogstatic", "Name:Test Fog Static\nManaCost:2 G\nTypes:Enchantment\n"
                  "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Creature | Prevent$ True\n"},
    {"predation", "Name:Test Predation\nManaCost:B\nTypes:Sorcery\nA:SP$ RepeatEach | RepeatCards$ Creature.OppCtrl | "
                  "ChooseOrder$ True | UseImprinted$ True | RepeatSubAbility$ DBToken\n"
                  "SVar:DBToken:DB$ Token | TokenScript$ g_4_4_beast | TokenOwner$ You | RememberTokens$ True | "
                  "SubAbility$ DBFight\n"
                  "SVar:DBFight:DB$ Fight | Defined$ Imprinted & Remembered | SubAbility$ DBCleanup\n"
                  "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 26; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 28; ++i) {
        deck.addCard("Test Wall", "main");
    }
    for (const char *name :
         {"Test Predation", "Test Doubler", "Test Anthem", "Test Flyer Anthem", "Test Opposing Flyer Anthem",
          "Test Shield Wall", "Test Pro Bear", "Test Ogre", "Test Brute", "Test Damage Doubler", "Test Fog Static",
          "Test Opposing Lifelink Anthem", "Test Lifelink Anthem", "Test Source Fog", "Test Dragon Lifelink Anthem",
          "Test Dragon P/T Anthem", "Test Opposing P/T Anthem", "Test Giant"}) {
        deck.addCard(name, "main");
        deck.addCard(name, "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8607Test : public ::testing::Test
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
        server.library.addTokenScript("g_4_4_beast", "Name:Beast Token\nManaCost:no cost\nColors:green\n"
                                                     "Types:Creature Beast\nPT:4/4\nOracle:\n");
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

    static Event_PromptRequest requestOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_PromptRequest::ext) &&
                !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
                return event.GetExtension(Event_PromptRequest::ext);
            }
        }
        return {};
    }

    /// Answers the ChooseOrder prompt with the order as listed.
    static void orderAsListed(Server_Player *player, const GameEventStorage &ges)
    {
        const Event_PromptRequest ask = requestOf(ges);
        ASSERT_GT(ask.prompt().options_size(), 0);
        Command_PromptResponse cmd;
        cmd.set_prompt_id(ask.prompt().prompt_id());
        for (int i = 0; i < ask.prompt().options_size(); ++i) {
            cmd.add_option(unsigned(i));
        }
        ResponseContainer rc(0);
        GameEventStorage done;
        ASSERT_EQ(player->cmdPromptResponse(cmd, rc, done), Response::RespOk);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

static QList<Server_Card *> beasts(Server_Player *p)
{
    QList<Server_Card *> out;
    for (Server_Card *c : p->getZones().value(ZoneNames::TABLE)->getCards()) {
        if (c->getName() == QLatin1String("Beast Token")) {
            out.append(c);
        }
    }
    return out;
}

TEST_F(T8607Test, EachBeastFightsADifferentCreatureAndUndoTakesItAllBack)
{
    startGame();
    put(players[1], "Test Wall");
    put(players[1], "Test Wall");
    put(players[2], "Test Wall");
    Server_Card *spell = put(players[0], "Test Predation", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    orderAsListed(players[0], ges);
    const QList<Server_Card *> made = beasts(players[0]);
    ASSERT_EQ(made.size(), 3);
    for (Server_Card *beast : made) {
        EXPECT_EQ(beast->getDamage(), 0) << "a 0-power wall deals nothing";
    }
    int walls = 0;
    for (Server_Player *p : {players[1], players[2]}) {
        for (Server_Card *c : zone(p, ZoneNames::TABLE)->getCards()) {
            EXPECT_EQ(c->getDamage(), 4) << "each wall fought exactly one Beast";
            ++walls;
        }
    }
    EXPECT_EQ(walls, 3);
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(beasts(players[0]).size(), 0);
    for (Server_Player *p : {players[1], players[2]}) {
        for (Server_Card *c : zone(p, ZoneNames::TABLE)->getCards()) {
            EXPECT_EQ(c->getDamage(), 0);
        }
    }
}

TEST_F(T8607Test, ALethallyDamagedCreatureDiesAndUndoBringsItBack)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *spell = put(players[0], "Test Predation", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_EQ(beasts(players[0]).size(), 1);
    EXPECT_EQ(beasts(players[0]).first()->getDamage(), 2);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 0);
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_EQ(beasts(players[0]).size(), 0);
    EXPECT_EQ(bear->getDamage(), 0) << "undo clears the damage the fight marked";
}

TEST_F(T8607Test, ATokenDoublerRefusesTheFightInsteadOfSkippingIt)
{
    startGame();
    put(players[0], "Test Doubler");
    Server_Card *wall = put(players[1], "Test Wall");
    Server_Card *spell = put(players[0], "Test Predation", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], spell, ges), Response::RespOk) << "the spell is refused, not half-resolved";
    EXPECT_EQ(beasts(players[0]).size(), 0);
    EXPECT_EQ(wall->getDamage(), 0);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 1);
}

TEST_F(T8607Test, AnAnthemOnTheBoardRefusesTheFightBecauseTheTokenIsNotItsScript)
{
    startGame();
    put(players[0], "Test Anthem");
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *spell = put(players[0], "Test Predation", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], spell, ges), Response::RespOk) << "the spell is refused, not half-resolved";
    EXPECT_EQ(beasts(players[0]).size(), 0);
    EXPECT_EQ(bear->getDamage(), 0);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 1);
}

/// Resolves Predation against one opposing creature with `ownCard` already on the board. A refused case must record a
/// gap whose detail contains `reason`, so each case is tied to its own refusal branch.
#define REFUSAL_CASE(Name, ownCard, oppCard, reason)                                                                   \
    TEST_F(T8607Test, Name)                                                                                            \
    {                                                                                                                  \
        startGame();                                                                                                   \
        if (qstrlen(ownCard) > 0) {                                                                                    \
            put(players[0], ownCard);                                                                                  \
        }                                                                                                              \
        Server_Card *victim = put(players[1], oppCard);                                                                \
        Server_Card *spell = put(players[0], "Test Predation", ZoneNames::STACK);                                      \
        ASSERT_NE(spell, nullptr);                                                                                     \
        GameEventStorage ges;                                                                                          \
        EXPECT_NE(resolve(players[0], spell, ges), Response::RespOk);                                                  \
        EXPECT_EQ(beasts(players[0]).size(), 0);                                                                       \
        EXPECT_EQ(victim->getDamage(), 0);                                                                             \
        EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 1);                                           \
        bool found = false;                                                                                            \
        for (const gaplog::GapRecord &gap : game->gapRecorder().snapshot().gaps) {                                     \
            found = found || gap.detail.contains(QStringLiteral(reason));                                              \
        }                                                                                                              \
        EXPECT_TRUE(found) << "no gap mentions: " << reason;                                                           \
    }

TEST_F(T8607Test, ControlWithNothingInTheWayTheFightResolves)
{
    startGame();
    Server_Card *wall = put(players[1], "Test Wall");
    Server_Card *spell = put(players[0], "Test Predation", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(beasts(players[0]).size(), 1);
    EXPECT_EQ(wall->getDamage(), 4);
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(wall->getDamage(), 0) << "undo clears the damage on a creature that survived the fight";
    EXPECT_EQ(beasts(players[0]).size(), 0);
}

// The refusal turns on the fighter's power reaching the 4/4 token's toughness: 3 fights on, 4 (below) refuses.
TEST_F(T8607Test, AFighterWithPowerJustBelowTheTokensToughnessStillFights)
{
    startGame();
    Server_Card *brute = put(players[1], "Test Brute");
    Server_Card *spell = put(players[0], "Test Predation", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_EQ(beasts(players[0]).size(), 1);
    EXPECT_EQ(brute->getDamage(), 4);
    EXPECT_EQ(beasts(players[0]).first()->getDamage(), 3);
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(brute->getDamage(), 0);
    EXPECT_EQ(beasts(players[0]).size(), 0);
}

TEST_F(T8607Test, AFlyingOnlyKeywordStaticDoesNotStopTheFight)
{
    startGame();
    put(players[0], "Test Flyer Anthem");
    put(players[1], "Test Opposing Flyer Anthem");
    Server_Card *wall = put(players[1], "Test Wall");
    Server_Card *spell = put(players[0], "Test Predation", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(wall->getDamage(), 4);
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(wall->getDamage(), 0);
}

TEST_F(T8607Test, AKeywordStaticThatCannotTouchEitherFighterDoesNotStopTheFight)
{
    startGame();
    put(players[0], "Test Dragon Lifelink Anthem");
    put(players[1], "Test Dragon Lifelink Anthem");
    Server_Card *wall = put(players[1], "Test Wall");
    Server_Card *spell = put(players[0], "Test Predation", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(wall->getDamage(), 4);
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(wall->getDamage(), 0);
    EXPECT_EQ(beasts(players[0]).size(), 0);
}

REFUSAL_CASE(ALifelinkStaticOnTheCastersSideRefusesTheFight,
             "Test Lifelink Anthem",
             "Test Wall",
             "keywords would change")
REFUSAL_CASE(AFighterWithSourcePreventionRefusesTheFight, "", "Test Source Fog", "stops the fighter's damage")
REFUSAL_CASE(AFighterWithProtectionRefusesTheFight, "", "Test Pro Bear", "keyword changes its damage")
REFUSAL_CASE(ANonPreventionDamageReplacerRefusesTheFight,
             "Test Damage Doubler",
             "Test Wall",
             "changes how damage is dealt")
REFUSAL_CASE(ALifelinkStaticAffectingTheFighterRefusesTheFight,
             "Test Opposing Lifelink Anthem",
             "Test Wall",
             "keywords would change")
REFUSAL_CASE(APreventionReplacerRefusesTheFight, "Test Fog Static", "Test Wall", "changes how damage is dealt")
REFUSAL_CASE(APreventionKeywordOnTheFighterRefusesTheFight, "", "Test Shield Wall", "stops the token's damage")

TEST_F(T8607Test, AFighterWithPowerAboveTheTokensToughnessKillsTheTokenAndUndoBringsItBack)
{
    startGame();
    Server_Card *giant = put(players[1], "Test Giant");
    Server_Card *spell = put(players[0], "Test Predation", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(beasts(players[0]).size(), 0) << "the 4/4 token took 6 damage and died";
    ASSERT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_EQ(giant->getDamage(), 4) << "the fighter still took the token's 4 damage";
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(giant->getDamage(), 0);
    EXPECT_EQ(beasts(players[0]).size(), 0);
}

TEST_F(T8607Test, AFighterWhosePowerReachesTheTokensToughnessTradeAndUndoBringsAllBack)
{
    startGame();
    Server_Card *ogre = put(players[1], "Test Ogre");
    Server_Card *spell = put(players[0], "Test Predation", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(beasts(players[0]).size(), 0) << "the token died in the fight";
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 0) << "the 4/4 ogre died too";
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_EQ(ogre->getDamage(), 0);
    EXPECT_EQ(beasts(players[0]).size(), 0);
}

TEST_F(T8607Test, APtStaticThatCannotReachTheTokenOrFighterDoesNotStopTheFight)
{
    startGame();
    put(players[0], "Test Dragon P/T Anthem");
    put(players[1], "Test Dragon P/T Anthem");
    Server_Card *wall = put(players[1], "Test Wall");
    Server_Card *spell = put(players[0], "Test Predation", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(beasts(players[0]).size(), 1);
    EXPECT_EQ(wall->getDamage(), 4);
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(wall->getDamage(), 0);
    EXPECT_EQ(beasts(players[0]).size(), 0);
}

TEST_F(T8607Test, APtStaticThatOnlyAffectsTheFighterIsReadFromTheFightersFacts)
{
    startGame();
    put(players[1], "Test Opposing P/T Anthem"); // the opponent's creatures, the Wall included, get +2/+2
    Server_Card *wall = put(players[1], "Test Wall");
    {
        GameEventStorage setup;
        game->recomputeStatics(setup);
    }
    ASSERT_EQ(wall->getPT(), QStringLiteral("2/11"));
    Server_Card *spell = put(players[0], "Test Predation", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_EQ(beasts(players[0]).size(), 1);
    EXPECT_EQ(beasts(players[0]).first()->getDamage(), 2) << "the pumped Wall fights as a 2/11";
    EXPECT_EQ(wall->getDamage(), 4);
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(wall->getDamage(), 0);
    EXPECT_EQ(beasts(players[0]).size(), 0);
}

TEST_F(T8607Test, PredationOverTwentyOneCreaturesResolvesAndUndoes)
{
    startGame();
    QList<Server_Card *> walls;
    for (int i = 0; i < 25; ++i) {
        Server_Card *wall = put(players[1], "Test Wall");
        ASSERT_NE(wall, nullptr);
        walls.append(wall);
    }
    Server_Card *spell = put(players[0], "Test Predation", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    orderAsListed(players[0], ges);
    EXPECT_EQ(beasts(players[0]).size(), 25);
    for (Server_Card *wall : walls) {
        EXPECT_EQ(wall->getDamage(), 4);
    }
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(beasts(players[0]).size(), 0);
    for (Server_Card *wall : walls) {
        EXPECT_EQ(wall->getDamage(), 0);
    }
}

TEST_F(T8607Test, ARefusalComesBeforeTheOrderQuestion)
{
    startGame();
    put(players[0], "Test Fog Static");
    put(players[1], "Test Wall");
    put(players[1], "Test Wall");
    Server_Card *spell = put(players[0], "Test Predation", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(requestOf(ges).prompt().options_size(), 0) << "the refused resolve must not ask to order the cards";
    EXPECT_EQ(beasts(players[0]).size(), 0);
}

TEST_F(T8607Test, ATokenDoublerRefusesBeforeTheOrderQuestion)
{
    startGame();
    put(players[0], "Test Doubler");
    put(players[1], "Test Wall");
    put(players[1], "Test Wall");
    Server_Card *spell = put(players[0], "Test Predation", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(requestOf(ges).prompt().options_size(), 0) << "the refused resolve must not ask to order the cards";
    EXPECT_EQ(beasts(players[0]).size(), 0);
}

TEST_F(T8607Test, OnlyTheTokensThatTookLethalDamageDieAndUndoTakesItAllBack)
{
    startGame();
    put(players[1], "Test Giant");
    Server_Card *wall = put(players[1], "Test Wall");
    Server_Card *spell = put(players[0], "Test Predation", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    orderAsListed(players[0], ges);
    ASSERT_EQ(beasts(players[0]).size(), 1) << "only the Wall's token survived";
    EXPECT_EQ(beasts(players[0]).first()->getDamage(), 0);
    EXPECT_EQ(wall->getDamage(), 4);
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(beasts(players[0]).size(), 0);
    EXPECT_EQ(wall->getDamage(), 0);
}

} // namespace

TEST(T8607Parse, ImprintedAndRememberedNeedsThePassesOwnTokenLink)
{
    const auto planFor = [](const QString &token) {
        const QMap<QString, QString> svars{{"DBToken", token},
                                           {"DBFight", "DB$ Fight | Defined$ Imprinted & Remembered"}};
        return rules::RepeatEachPlan::parse(
            rules::ScriptAbility::parse("DB$ RepeatEach | RepeatCards$ Creature.OppCtrl | UseImprinted$ True | "
                                        "RepeatSubAbility$ DBToken"),
            svars);
    };
    EXPECT_TRUE(
        planFor("DB$ Token | TokenScript$ g_4_4_beast | RememberTokens$ True | SubAbility$ DBFight").isSupported());
    EXPECT_FALSE(planFor("DB$ Token | TokenScript$ g_4_4_beast | TokenAmount$ 2 | RememberTokens$ True | "
                         "SubAbility$ DBFight")
                     .isSupported());
    EXPECT_FALSE(planFor("DB$ Token | TokenScript$ g_4_4_beast | SubAbility$ DBFight").isSupported());
}
