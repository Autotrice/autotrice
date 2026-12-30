/** @file fix_1940_tgt_constraints_enforcement_test.cpp
 *  @brief Shared target constraints: prove rejection per API and attribute TargetingPlayerControls (#1940).
 *         The shared target reader judges TargetsWithSameController$, TargetsWithDifferentControllers$,
 *         TargetsForEachPlayer$ and TargetUnique$ for every API with ValidTgts$, so a violating set must be
 *         refused when the targets are read - also for the family effects (CopyPermanent, Assimilate, ...) that
 *         never listed those keys themselves. Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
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
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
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
    {"golem", "Name:Test Golem\nManaCost:4\nTypes:Creature Golem\nPT:4/4\n"},
    // CopyPermanent is a family effect: none of the constraint keys is in its own parameter list.
    {"same", "Name:Test Same Controller\nManaCost:2 U\nTypes:Sorcery\nA:SP$ CopyPermanent | ValidTgts$ Creature | "
             "TargetMin$ 2 | TargetMax$ 2 | TargetsWithSameController$ True\n"},
    {"different", "Name:Test Different Controllers\nManaCost:2 U\nTypes:Sorcery\nA:SP$ CopyPermanent | "
                  "ValidTgts$ Creature | TargetMin$ 2 | TargetMax$ 2 | TargetsWithDifferentControllers$ True\n"},
    {"each", "Name:Test Each Player\nManaCost:2 U\nTypes:Sorcery\nA:SP$ CopyPermanent | ValidTgts$ Creature | "
             "TargetMin$ 2 | TargetMax$ 2 | TargetsForEachPlayer$ True\n"},
    {"unique", "Name:Test Unique\nManaCost:1 U\nTypes:Sorcery\nA:SP$ CopyPermanent | ValidTgts$ Creature | "
               "SubAbility$ DBUnique\nSVar:DBUnique:DB$ Tap | ValidTgts$ Creature | TargetUnique$ True\n"},
    // Assimilate rewrites to ChangeZone, which takes several arrows; the constraint keys are shared.
    {"assim", "Name:Test Assimilate\nManaCost:2 B\nTypes:Sorcery\nA:SP$ Assimilate | TgtZone$ Graveyard | "
              "ValidTgts$ Creature.OppOwn | TargetMin$ 2 | TargetMax$ 2 | TargetsForEachPlayer$ True\n"},
    // GainControl is a built-in multi-target effect: the shared reader judges the keys it does not list itself.
    {"gain", "Name:Test Gain\nManaCost:2 U\nTypes:Sorcery\nA:SP$ GainControl | ValidTgts$ Creature | TargetMin$ 2 | "
             "TargetMax$ 2 | TargetsWithSameController$ True\n"},
    {"taptwo", "Name:Test Tap Two\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Tap | ValidTgts$ Creature | TargetMin$ 2 | "
               "TargetMax$ 2 | TargetsWithSameController$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Same Controller", "Test Different Controllers", "Test Each Player", "Test Unique",
                             "Test Assimilate", "Test Gain", "Test Tap Two"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 3; ++i) {
        deck.addCard("Test Golem", "main");
    }
    for (int i = 0; i < 27; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class Fix1940TgtConstraintsEnforcementTest : public ::testing::Test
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

    static bool answer(Server_Player *player, int promptId, int optionIndex)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        cmd.add_option(optionIndex);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdPromptResponse(cmd, rc, ges) == Response::RespOk;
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

    /// The reason of the RESOLVE_REFUSED notice the resolve wrote, or an empty string.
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

    /// Resolves @p spell with @p targets as @p player and expects the constraint refusal containing @p expected.
    void expectRefused(Server_Player *player,
                       Server_Card *spell,
                       const QList<Server_ArrowTarget *> &targets,
                       const QString &expected)
    {
        for (Server_ArrowTarget *target : targets) {
            ASSERT_EQ(arrow(player, spell, target), Response::RespOk);
        }
        GameEventStorage ges;
        EXPECT_EQ(resolve(player, spell, ges), Response::RespContextError);
        EXPECT_TRUE(refusalOf(ges).contains(expected))
            << refusalOf(ges).toStdString() << " (wanted " << expected.toStdString() << ")";
    }
};

/// The rules side accepts the four shared constraint keys on family APIs that never listed them.
TEST_F(Fix1940TgtConstraintsEnforcementTest, SharedTargetKeysAreAcceptedForFamilyApis)
{
    const auto reasons = [](const char *line) {
        return rules::checkAbilityLink(rules::ScriptAbility::parse(QString::fromLatin1(line)));
    };
    for (const char *line :
         {"SP$ CopyPermanent | ValidTgts$ Creature | TargetsWithSameController$ True",
          "SP$ CopyPermanent | ValidTgts$ Creature | TargetsWithDifferentControllers$ True",
          "SP$ CopyPermanent | ValidTgts$ Creature | TargetsForEachPlayer$ True",
          "SP$ CopyPermanent | ValidTgts$ Creature | TargetUnique$ True",
          "SP$ Assimilate | TgtZone$ Graveyard | ValidTgts$ Creature.OppOwn | TargetsForEachPlayer$ True",
          "SP$ Play | ValidTgts$ Instant.OppCtrl | TgtZone$ Graveyard | ValidSA$ Spell | WithoutManaCost$ True | "
          "TargetsForEachPlayer$ True",
          "SP$ GainControl | ValidTgts$ Creature | TargetsWithSameController$ True",
          "SP$ GainControl | ValidTgts$ Creature | TargetUnique$ True"}) {
        const QStringList why = reasons(line);
        EXPECT_TRUE(why.isEmpty()) << line << " -> " << why.join(", ").toStdString();
    }
}

/// A TargetingPlayerControls$ that is not True (or has no picker) is refused under its own key, not
/// TargetingPlayer's: the two keys are judged together in sharedTargetKeySupported.
TEST_F(Fix1940TgtConstraintsEnforcementTest, TargetingPlayerControlsIsAttributedToItsOwnKey)
{
    const auto attribution = [](const char *api, const char *line) {
        const QStringList why = rules::checkAbilityLink(rules::ScriptAbility::parse(QString::fromLatin1(line)));
        EXPECT_TRUE(why.contains(QStringLiteral("param:%1.TargetingPlayerControls").arg(QLatin1String(api))))
            << line << " -> " << why.join(", ").toStdString();
        EXPECT_FALSE(why.contains(QStringLiteral("param:%1.TargetingPlayer").arg(QLatin1String(api))))
            << line << " -> " << why.join(", ").toStdString();
    };
    attribution("Destroy", "SP$ Destroy | ValidTgts$ Creature | TargetingPlayer$ Player.Opponent | "
                           "TargetingPlayerControls$ False");
    attribution("CopyPermanent", "SP$ CopyPermanent | ValidTgts$ Creature | TargetingPlayer$ Player.Opponent | "
                                 "TargetingPlayerControls$ False");
    attribution("Assimilate", "SP$ Assimilate | TgtZone$ Graveyard | ValidTgts$ Creature.OppOwn | "
                              "TargetingPlayer$ Player.Opponent | TargetingPlayerControls$ False");
    attribution("Play", "SP$ Play | ValidTgts$ Instant.OppCtrl | TgtZone$ Graveyard | ValidSA$ Spell | "
                        "WithoutManaCost$ True | TargetingPlayer$ Player.Opponent | TargetingPlayerControls$ False");
    attribution("Tap", "SP$ Tap | ValidTgts$ Creature | TargetingPlayerControls$ True");
    // A bad picker is the picker's reason; the controls flag itself is True and is not blamed.
    const QStringList why = rules::checkAbilityLink(rules::ScriptAbility::parse(
        QStringLiteral("SP$ Destroy | ValidTgts$ Creature | TargetingPlayer$ Player.Frobnicated | "
                       "TargetingPlayerControls$ True")));
    EXPECT_TRUE(why.contains(QStringLiteral("param:Destroy.TargetingPlayer"))) << why.join(", ").toStdString();
    EXPECT_FALSE(why.contains(QStringLiteral("param:Destroy.TargetingPlayerControls"))) << why.join(", ").toStdString();
}

/// TargetsWithSameController$ refuses a set with two controllers (CopyPermanent, a family effect).
TEST_F(Fix1940TgtConstraintsEnforcementTest, SameControllerRefusesTwoControllers)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *golem = put(players[2], "Test Golem");
    Server_Card *spell = put(players[0], "Test Same Controller", ZoneNames::STACK);
    expectRefused(players[0], spell, {bear, golem}, QStringLiteral("share one controller"));
}

/// The same reader judges a built-in multi-target effect (GainControl) as well.
TEST_F(Fix1940TgtConstraintsEnforcementTest, GainControlEnforcesSameController)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *golem = put(players[2], "Test Golem");
    Server_Card *spell = put(players[0], "Test Gain", ZoneNames::STACK);
    expectRefused(players[0], spell, {bear, golem}, QStringLiteral("share one controller"));
}

/// TargetsWithDifferentControllers$ refuses a set controlled by one player.
TEST_F(Fix1940TgtConstraintsEnforcementTest, DifferentControllersRefusesOneController)
{
    startGame();
    Server_Card *first = put(players[1], "Test Bear");
    Server_Card *second = put(players[1], "Test Golem");
    Server_Card *spell = put(players[0], "Test Different Controllers", ZoneNames::STACK);
    expectRefused(players[0], spell, {first, second}, QStringLiteral("different controllers"));
}

/// TargetsForEachPlayer$ is the same "one per player" check.
TEST_F(Fix1940TgtConstraintsEnforcementTest, EachPlayerRefusesTwoTargetsFromOnePlayer)
{
    startGame();
    Server_Card *first = put(players[1], "Test Bear");
    Server_Card *second = put(players[1], "Test Golem");
    Server_Card *spell = put(players[0], "Test Each Player", ZoneNames::STACK);
    expectRefused(players[0], spell, {first, second}, QStringLiteral("different controllers"));
}

/// TargetUnique$: a duplicate can never be submitted - the arrow command refuses a second arrow from one spell
/// to the same target - and two distinct targets still resolve and undo.
TEST_F(Fix1940TgtConstraintsEnforcementTest, TargetUniqueRefusesADuplicateAndAcceptsDistinctTargets)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *golem = put(players[1], "Test Golem");
    Server_Card *spell = put(players[0], "Test Unique", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    EXPECT_EQ(arrow(players[0], spell, bear), Response::RespContextError)
        << "a duplicate never reaches the resolver: the arrow is refused";
    ASSERT_EQ(arrow(players[0], spell, golem), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    GameEventStorage undo;
    EXPECT_EQ(undoResolve(players[0], undo), Response::RespOk);
}

/// The same reader judges Assimilate (a registered family rewriting to ChangeZone).
TEST_F(Fix1940TgtConstraintsEnforcementTest, AssimilateEnforcesEachPlayer)
{
    startGame();
    Server_Card *first = put(players[1], "Test Bear", ZoneNames::GRAVE);
    Server_Card *second = put(players[1], "Test Golem", ZoneNames::GRAVE);
    Server_Card *spell = put(players[0], "Test Assimilate", ZoneNames::STACK);
    expectRefused(players[0], spell, {first, second}, QStringLiteral("different controllers"));
}

/// A satisfying set still resolves and undoes as one unit (the constraint is not a blanket refusal).
TEST_F(Fix1940TgtConstraintsEnforcementTest, SameControllerAcceptsOneControllerAndUndoes)
{
    startGame();
    Server_Card *first = put(players[1], "Test Bear");
    Server_Card *second = put(players[1], "Test Golem");
    Server_Card *spell = put(players[0], "Test Tap Two", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, first), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, second), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    GameEventStorage undo;
    EXPECT_EQ(undoResolve(players[0], undo), Response::RespOk);
}

} // namespace
