/** @file train_t8_370_acting_player_reader_smaller_keys_p1_test.cpp
 *  @brief Optional$ on Scry (each player / opponent may scry), GainControl and RepeatEach, and the
 *         `Activator$ Player.EnchantedController` form: the support check no longer raises their reasons.
 *         Scripts are the Forge lines of the cards named in each test.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

QStringList faceReasons(const QString &lines)
{
    const rules::CardScript script =
        rules::CardScript::parse(QStringLiteral("Name:Sample\nManaCost:1\nTypes:Creature Test\nPT:1/1\n") + lines);
    QStringList all;
    for (const rules::AbilitySupport &a : rules::checkSupport(script.faces.first()).abilities) {
        all.append(a.reasons);
    }
    return all;
}

QStringList linkReasons(const QString &line)
{
    return rules::checkAbilityLink(rules::ScriptAbility::parse(line));
}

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

const char *kMayScript =
    "Name:Test May Loop\nManaCost:B\nTypes:Sorcery\nA:SP$ RepeatEach | RepeatPlayers$ Player.Opponent | "
    "RepeatSubAbility$ DBGain | Optional$ True | SubAbility$ DBTail\nSVar:DBGain:DB$ GainLife | "
    "Defined$ Player.IsRemembered | LifeAmount$ 2\nSVar:DBTail:DB$ GainLife | Defined$ You | LifeAmount$ 1\n";
const char *kScripts[][2] = {
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"mayLoop", kMayScript},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"gatedLoop", "Name:Test Gated Loop\nManaCost:B\nTypes:Sorcery\n"
                  "A:SP$ RepeatEach | RepeatPlayers$ Player.Opponent | RepeatSubAbility$ DBGain | "
                  "ConditionPresent$ Creature.YouCtrl | ConditionCompare$ GE1 | SubAbility$ DBTail\n"
                  "SVar:DBGain:DB$ GainLife | Defined$ Player.IsRemembered | LifeAmount$ 2\n"
                  "SVar:DBTail:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    {"maySteal", "Name:Test May Steal\nManaCost:2 U\nTypes:Sorcery\n"
                 "A:SP$ GainControl | ValidTgts$ Creature | Optional$ True | SubAbility$ DBTail\n"
                 "SVar:DBTail:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test May Loop", "main");
    deck.addCard("Test May Steal", "main");
    deck.addCard("Test Gated Loop", "main");
    deck.addCard("Test Bear", "main");
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class RepeatEachOptionalResolveTest : public ::testing::Test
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
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to @p to and returns it.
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

    static Response::ResponseCode
    answer(Server_Player *player, unsigned promptId, std::initializer_list<unsigned> options, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (unsigned o : options) {
            cmd.add_option(o);
        }
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    /// Answers the one pending question with option @p option, as the player it is addressed to.
    void answerPending(int option)
    {
        const PendingResolve *pending = game->getPendingResolve();
        ASSERT_NE(pending, nullptr);
        Server_Player *responder = nullptr;
        for (Server_Player *p : players) {
            if (p->getPlayerId() == pending->responderId) {
                responder = p;
            }
        }
        ASSERT_NE(responder, nullptr);
        Command_PromptResponse response;
        response.set_prompt_id(pending->promptId);
        response.add_option(option);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(responder->cmdPromptResponse(response, rc, ges), Response::RespOk);
        ges.sendToGame(game);
    }
};

} // namespace

// Eager Construct / Myr Custodian: "each player / each opponent may scry 1" asks each of them, not the caster.
TEST(ActingPlayerReaderSmallerKeysP1, ScryOptionalForOtherPlayersIsRead)
{
    EXPECT_EQ(faceReasons(QStringLiteral(
                  "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ "
                  "DBScry | TriggerDescription$ x\n"
                  "SVar:DBScry:DB$ Scry | ScryNum$ 1 | Defined$ Player | Optional$ True\n")),
              QStringList{});
    EXPECT_EQ(faceReasons(QStringLiteral(
                  "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ "
                  "TrigScry | TriggerDescription$ x\n"
                  "SVar:TrigScry:DB$ Scry | ScryNum$ 2 | SubAbility$ DBScry\n"
                  "SVar:DBScry:DB$ Scry | ScryNum$ 1 | Defined$ Opponent | Optional$ True\n")),
              QStringList{});
    // Kaya, Intangible Slayer's second ability: no ScryNum$ (scry 1).
    EXPECT_FALSE(linkReasons(QStringLiteral("DB$ Scry | Defined$ Opponent | Optional$ True"))
                     .contains(QStringLiteral("param:Scry.Optional")));
}

// A named player the server can't ask one by one (a targeted one, a card's controller) still stays manual.
TEST(ActingPlayerReaderSmallerKeysP1, ScryOptionalForOtherFormsStaysManual)
{
    EXPECT_TRUE(linkReasons(QStringLiteral("DB$ Scry | Defined$ TriggeredPlayer | Optional$ True"))
                    .contains(QStringLiteral("param:Scry.Optional")));
    EXPECT_TRUE(linkReasons(QStringLiteral("DB$ Scry | ValidTgts$ Player | Defined$ Opponent | Optional$ True"))
                    .contains(QStringLiteral("param:Scry.Optional")));
    EXPECT_TRUE(rules::scryAsksEachPlayer(
        rules::ScriptAbility::parse(QStringLiteral("DB$ Surveil | Defined$ Player.Opponent | Optional$ True"))));
    EXPECT_FALSE(rules::scryAsksEachPlayer(rules::ScriptAbility::parse(QStringLiteral("DB$ Scry | Optional$ True"))));
    EXPECT_FALSE(
        rules::scryAsksEachPlayer(rules::ScriptAbility::parse(QStringLiteral("DB$ Scry | Defined$ Opponent"))));
}

// Slicer, Hired Muscle: a GainControl that the controller may decline.
TEST(ActingPlayerReaderSmallerKeysP1, GainControlOptionalIsRead)
{
    EXPECT_FALSE(
        faceReasons(QStringLiteral("T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ Opponent | Execute$ TrigGainControl | "
                                   "TriggerZones$ Battlefield | TriggerDescription$ x\n"
                                   "SVar:TrigGainControl:DB$ GainControl | Optional$ True | NewController$ "
                                   "TriggeredPlayer | LoseControl$ EOT | Untap$ True\n"))
            .contains(QStringLiteral("param:GainControl.Optional")));
    EXPECT_TRUE(linkReasons(QStringLiteral("DB$ GainControl | Defined$ Self | Optional$ Targeted"))
                    .contains(QStringLiteral("param:GainControl.Optional")));
}

// Deceiver of Form: the caster's one "may" before the RepeatEach passes.
TEST(ActingPlayerReaderSmallerKeysP1, RepeatEachOptionalIsRead)
{
    EXPECT_FALSE(
        faceReasons(
            QStringLiteral("T:Mode$ Phase | Phase$ BeginCombat | ValidPlayer$ You | TriggerZones$ Battlefield | "
                           "Execute$ CloneArmy | TriggerDescription$ x\n"
                           "SVar:CloneArmy:DB$ RepeatEach | UseImprinted$ True | RepeatCards$ Creature.YouCtrl+Other | "
                           "RepeatSubAbility$ DBCopy | Optional$ True | OptionPrompt$ Clone?\n"
                           "SVar:DBCopy:DB$ Clone | Defined$ Remembered | CloneTarget$ Imprinted | Duration$ "
                           "UntilEndOfTurn\n"))
            .contains(QStringLiteral("param:RepeatEach.Optional")));
    EXPECT_TRUE(
        faceReasons(QStringLiteral(
                        "T:Mode$ Phase | Phase$ BeginCombat | ValidPlayer$ You | Execute$ R | TriggerDescription$ x\n"
                        "SVar:R:DB$ RepeatEach | RepeatCards$ Creature.YouCtrl | RepeatSubAbility$ DBCopy | "
                        "Optional$ Targeted\n"
                        "SVar:DBCopy:DB$ Untap | Defined$ Remembered\n"))
            .contains(QStringLiteral("param:RepeatEach.Optional")));
}

// Merseine: only the controller of the enchanted creature may activate it.
TEST(ActingPlayerReaderSmallerKeysP1, EnchantedControllerActivatorIsRead)
{
    const QString line = QStringLiteral(
        "A:AB$ RemoveCounter | Activator$ Player.EnchantedController | Cost$ 1 | CounterType$ NET | CounterNum$ 1\n");
    EXPECT_FALSE(faceReasons(line).contains(QStringLiteral("param:RemoveCounter.Activator")));
    const rules::ActivationRestriction restriction = rules::ActivationRestriction::parse(
        rules::ScriptAbility::parse(QStringLiteral("AB$ RemoveCounter | Activator$ Player.EnchantedController")));
    EXPECT_EQ(restriction.activator, rules::ActivationRestriction::Activator::EnchantedController);
    EXPECT_TRUE(restriction.activatorAllows(false, false, true));
    EXPECT_FALSE(restriction.activatorAllows(true, true, false)); // the aura's own controller does not count
    EXPECT_FALSE(restriction.activatorAllows(false, false, false));
}

// Deceiver of Form: the caster's "may" is asked before any pass; declining runs no pass, only the tail.
TEST_F(RepeatEachOptionalResolveTest, AcceptedMayRunsThePasses)
{
    startGame();
    Server_Card *spell = put(players[0], "Test May Loop", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr) << "Optional$ True on RepeatEach asks the caster";
    EXPECT_EQ(pending->responderId, players[0]->getPlayerId());
    EXPECT_EQ(pending->spec.kind, PromptSpec::Confirm);
    answerPending(0); // yes
    EXPECT_EQ(players[1]->getLifeTotal(), 42);
    EXPECT_EQ(players[0]->getLifeTotal(), 41);
}

TEST_F(RepeatEachOptionalResolveTest, DeclinedMayRunsNoPassButTheTail)
{
    startGame();
    Server_Card *spell = put(players[0], "Test May Loop", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answerPending(1); // no
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    EXPECT_EQ(players[0]->getLifeTotal(), 41);
}

// "You may gain control of target creature": the caster is asked; a no leaves the creature and goes on with the rest.
TEST_F(RepeatEachOptionalResolveTest, MayGainControlAsksTheCasterAndUndoes)
{
    for (const bool accept : {true, false}) {
        startGame();
        Server_Card *bear = put(players[1], "Test Bear");
        Server_Card *spell = put(players[0], "Test May Steal", ZoneNames::STACK);
        ASSERT_NE(bear, nullptr);
        ASSERT_NE(spell, nullptr);
        Command_CreateArrow cmd;
        cmd.set_start_player_id(players[0]->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(players[1]->getPlayerId());
        cmd.set_target_zone(ZoneNames::TABLE);
        cmd.set_target_card_id(bear->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdCreateArrow(cmd, rc, ges), Response::RespOk);
        ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
        const PendingResolve *pending = game->getPendingResolve();
        ASSERT_NE(pending, nullptr);
        EXPECT_EQ(pending->responderId, players[0]->getPlayerId());
        EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 0) << "nothing moves before the answer";
        answerPending(accept ? 0 : 1);
        EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), accept ? 1 : 0);
        EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), accept ? 0 : 1);
        EXPECT_EQ(players[0]->getLifeTotal(), 41);
        GameEventStorage undo;
        ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
        EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 1);
        EXPECT_EQ(players[0]->getLifeTotal(), 40);
        delete game;
        game = nullptr;
    }
}

// A loop whose own condition fails runs no pass; the step after it still runs.
TEST_F(RepeatEachOptionalResolveTest, ALoopWithAFailedPresentConditionRunsNoPass)
{
    for (const bool creature : {false, true}) {
        startGame();
        if (creature) {
            put(players[0], "Test Bear");
        }
        Server_Card *spell = put(players[0], "Test Gated Loop", ZoneNames::STACK);
        ASSERT_NE(spell, nullptr);
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
        EXPECT_EQ(players[1]->getLifeTotal(), creature ? 42 : 40);
        EXPECT_EQ(players[0]->getLifeTotal(), 41);
        delete game;
        game = nullptr;
    }
}
