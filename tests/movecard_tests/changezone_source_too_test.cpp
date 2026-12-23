/** @file changezone_source_too_test.cpp
 *  @brief `ThisDefinedAndTgts$ Self` on a targeted ChangeZone: the source of the ability moves together with the
 * targets, from the battlefield or a graveyard, with undo; the shapes that stay manual.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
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
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/zone_move_spec.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

namespace
{

class LowestRng : public RNG_Abstract
{
public:
    int calls = 0; ///< how often something drew a number (a shuffle draws one per card)
    unsigned int rand(int min, int) override
    {
        ++calls;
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

/// "Return this and another target creature to their owners' hands" and its kin, as Forge writes them.
const char *kScripts[][2] = {
    {"wizard", "Name:Test Wizard\nManaCost:2 U\nTypes:Creature Wizard\nPT:1/1\n"
               "A:AB$ ChangeZone | Cost$ T | ThisDefinedAndTgts$ Self | ValidTgts$ Creature | Origin$ Battlefield | "
               "Destination$ Hand | PlayerTurn$ True | ActivationPhases$ Upkeep->BeginCombat | "
               "ActivationFirstCombat$ True\n"},
    {"mangara", "Name:Test Mangara\nManaCost:1 W W\nTypes:Creature Wizard\nPT:1/1\n"
                "A:AB$ ChangeZone | Cost$ T | Origin$ Battlefield | Destination$ Exile | ValidTgts$ Permanent | "
                "ThisDefinedAndTgts$ Self\n"},
    {"stalker", "Name:Test Stalker\nManaCost:1 U\nTypes:Creature Elemental\nPT:2/1\n"
                "A:AB$ ChangeZone | Cost$ T | ValidTgts$ Creature.Other | ThisDefinedAndTgts$ Self | "
                "Origin$ Battlefield | Destination$ Library | LibraryPosition$ 0 | Shuffle$ True\n"},
    {"sand", "Name:Test Sand\nManaCost:1 G\nTypes:Creature Sand\nPT:2/2\n"
             "A:AB$ ChangeZone | Cost$ 0 | Origin$ Graveyard | Destination$ Battlefield | ActivationZone$ Graveyard | "
             "ValidTgts$ Land.YouOwn | ThisDefinedAndTgts$ Self | Tapped$ True\n"},
    {"squee", "Name:Test Squee\nManaCost:1 G\nTypes:Creature Goblin\nPT:3/3\n"
              "A:AB$ ChangeZone | Cost$ 0 | ThisDefinedAndTgts$ Self | Origin$ Graveyard | Destination$ Battlefield | "
              "ActivationZone$ Graveyard | ValidTgts$ Creature.YouOwn+Other | TargetMin$ 0 | TargetMax$ 1\n"},
    {"meadow", "Name:Test Meadow\nTypes:Land\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Wizard", "Test Mangara", "Test Stalker", "Test Sand", "Test Squee"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard(i % 2 ? "Test Bear" : "Test Meadow", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ChangeZoneSourceTooTest : public ::testing::Test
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

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                const QList<Server_Card *> before = to->getCards();
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                for (Server_Card *moved : to->getCards()) {
                    if (!before.contains(moved)) {
                        return moved; // a graveyard takes it on top, the battlefield at the end
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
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

    static QList<int> libraryIds(Server_Player *player)
    {
        QList<int> ids;
        for (const Server_Card *card : player->getZones().value(ZoneNames::DECK)->getCards()) {
            ids.append(card->getId());
        }
        return ids;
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

    /// Activates the first ability of @p card; returns the token it puts on the stack, or null when refused.
    static Server_Card *activate(Server_Player *player, const Server_Card *card)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_zone(card->getZone()->getName().toStdString());
        cmd.set_ability_index(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        if (player->cmdActivateAbility(cmd, rc, ges) != Response::RespOk) {
            return nullptr;
        }
        const QList<Server_Card *> stack = player->getZones().value(ZoneNames::STACK)->getCards();
        return stack.isEmpty() ? nullptr : stack.last();
    }

    /// Moves @p card between zones by hand.
    static void move(Server_Player *player, Server_Card *card, const char *to)
    {
        CardToMove entry;
        entry.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, card->getZone(), {&entry}, player->getZones().value(to), 0, 0),
                  Response::RespOk);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

TEST_F(ChangeZoneSourceTooTest, SupportCheckAndSpecRefuseTheSameShapes)
{
    using rules::ScriptAbility;
    const QString param = QStringLiteral("param:ChangeZone.ThisDefinedAndTgts");
    const QString base = QStringLiteral("AB$ ChangeZone | Cost$ T | ValidTgts$ Creature | Origin$ Battlefield | ");
    const auto refused = [&](const QString &line) {
        const ScriptAbility ability = ScriptAbility::parse(line);
        const bool support = rules::checkAbilityLink(ability).contains(param);
        const bool spec =
            rules::ZoneMoveSpec::parse(ability).unsupported.contains(QStringLiteral("zone-param:ThisDefinedAndTgts"));
        EXPECT_EQ(support, spec) << line.toStdString();
        return support;
    };
    for (const QString &good : {QStringLiteral("Destination$ Hand | ThisDefinedAndTgts$ Self"),
                                QStringLiteral("Destination$ Exile | ThisDefinedAndTgts$ Self | TargetMax$ 2"),
                                QStringLiteral("Destination$ Hand | ThisDefinedAndTgts$ Self | TargetMin$ 0"),
                                QStringLiteral("Destination$ Library | Shuffle$ True | ThisDefinedAndTgts$ Self")}) {
        EXPECT_FALSE(refused(base + good)) << good.toStdString();
        EXPECT_EQ(rules::checkAbilityLink(ScriptAbility::parse(base + good)), QStringList{}) << good.toStdString();
    }
    for (const QString &bad : {QStringLiteral("Destination$ Hand | ThisDefinedAndTgts$ ParentTarget"),
                               QStringLiteral("Destination$ Exile | ThisDefinedAndTgts$ TopOfLibrary"),
                               QStringLiteral("Destination$ Hand | ThisDefinedAndTgts$ Self | TargetMin$ X"),
                               QStringLiteral("Destination$ Hand | ThisDefinedAndTgts$ Self | TargetMax$ X"),
                               QStringLiteral("Destination$ Library | ThisDefinedAndTgts$ Self"),
                               QStringLiteral("Destination$ Exile | ThisDefinedAndTgts$ Self | RememberChanged$ True"),
                               QStringLiteral("Destination$ Exile | ThisDefinedAndTgts$ Self | "
                                              "Duration$ UntilHostLeavesPlay")}) {
        EXPECT_TRUE(refused(base + bad)) << bad.toStdString();
    }
    // A spell is on the stack, not where its targets are.
    EXPECT_TRUE(refused(QStringLiteral("SP$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | "
                                       "Destination$ Hand | ThisDefinedAndTgts$ Self")));
}

TEST_F(ChangeZoneSourceTooTest, BothReturnToHandAndUndoPutsBothBack)
{
    startGame();
    Server_Player *me = players[0];
    Server_Player *other = players[1];
    game->setActivePlayer(me->getPlayerId());
    game->setActivePhase(3); // the first main phase: before attackers are declared
    Server_Card *wizard = put(me, "Test Wizard", ZoneNames::TABLE);
    Server_Card *bear = put(other, "Test Bear", ZoneNames::TABLE);
    const int bears = count(other, ZoneNames::HAND, "Test Bear");
    Server_Card *token = activate(me, wizard);
    ASSERT_NE(token, nullptr);
    ASSERT_EQ(arrow(me, token, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(me, token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(me, ZoneNames::TABLE, "Test Wizard"), 0);
    EXPECT_EQ(count(me, ZoneNames::HAND, "Test Wizard"), 1);
    EXPECT_EQ(count(other, ZoneNames::TABLE, "Test Bear"), 0);
    EXPECT_EQ(count(other, ZoneNames::HAND, "Test Bear"), bears + 1);

    ASSERT_EQ(undoResolve(me), Response::RespOk);
    const auto expectBothBack = [&] {
        EXPECT_EQ(count(me, ZoneNames::TABLE, "Test Wizard"), 1);
        EXPECT_EQ(count(me, ZoneNames::HAND, "Test Wizard"), 0);
        EXPECT_EQ(count(other, ZoneNames::TABLE, "Test Bear"), 1);
        EXPECT_EQ(count(other, ZoneNames::HAND, "Test Bear"), bears);
    };
    expectBothBack();

    // #2124: the undo restores the whole game state, so the ability that came back still knows its source. Resolving
    // it again moves both again (never the target alone), and a second undo puts both back.
    ASSERT_FALSE(me->getZones().value(ZoneNames::STACK)->getCards().isEmpty());
    token = me->getZones().value(ZoneNames::STACK)->getCards().last();
    GameEventStorage again;
    ASSERT_EQ(resolve(me, token, again), Response::RespOk) << refusalOf(again).toStdString();
    EXPECT_EQ(count(me, ZoneNames::HAND, "Test Wizard"), 1);
    EXPECT_EQ(count(other, ZoneNames::HAND, "Test Bear"), bears + 1);
    ASSERT_EQ(undoResolve(me), Response::RespOk);
    expectBothBack();
}

TEST_F(ChangeZoneSourceTooTest, SourceGoneOnlyTheTargetMoves)
{
    startGame();
    Server_Player *me = players[0];
    Server_Card *mangara = put(me, "Test Mangara", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *token = activate(me, mangara);
    ASSERT_NE(token, nullptr);
    ASSERT_EQ(arrow(me, token, bear), Response::RespOk);
    move(me, mangara, ZoneNames::GRAVE);
    GameEventStorage ges;
    ASSERT_EQ(resolve(me, token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Bear"), 1);
    EXPECT_EQ(count(me, ZoneNames::GRAVE, "Test Mangara"), 1) << "it stays where it went";
    EXPECT_EQ(count(me, ZoneNames::EXILE, "Test Mangara"), 0);
}

TEST_F(ChangeZoneSourceTooTest, TargetGoneNothingMoves)
{
    startGame();
    Server_Player *me = players[0];
    Server_Card *stalker = put(me, "Test Stalker", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *token = activate(me, stalker);
    ASSERT_NE(token, nullptr);
    ASSERT_EQ(arrow(me, token, bear), Response::RespOk);
    move(players[1], bear, ZoneNames::GRAVE);
    GameEventStorage ges;
    ASSERT_EQ(resolve(me, token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(me, ZoneNames::TABLE, "Test Stalker"), 1) << "608.2b: no legal target, so the ability does nothing";
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 1);
}

TEST_F(ChangeZoneSourceTooTest, SourceTargetingItselfMovesOnce)
{
    startGame();
    Server_Player *me = players[0];
    Server_Card *mangara = put(me, "Test Mangara", ZoneNames::TABLE);
    Server_Card *token = activate(me, mangara);
    ASSERT_NE(token, nullptr);
    ASSERT_EQ(arrow(me, token, mangara), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(me, token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(me, ZoneNames::EXILE, "Test Mangara"), 1);
    ASSERT_EQ(undoResolve(me), Response::RespOk);
    EXPECT_EQ(count(me, ZoneNames::TABLE, "Test Mangara"), 1);
    EXPECT_EQ(count(me, ZoneNames::EXILE, "Test Mangara"), 0);
}

TEST_F(ChangeZoneSourceTooTest, BothOwnersShuffle)
{
    startGame();
    Server_Player *me = players[0];
    Server_Player *other = players[1];
    Server_Card *stalker = put(me, "Test Stalker", ZoneNames::TABLE);
    Server_Card *bear = put(other, "Test Bear", ZoneNames::TABLE);
    const int mine = me->getZones().value(ZoneNames::DECK)->getCards().size();
    const int theirs = other->getZones().value(ZoneNames::DECK)->getCards().size();
    const QList<int> mineOrder = libraryIds(me);
    const QList<int> theirsOrder = libraryIds(other);
    Server_Card *token = activate(me, stalker);
    ASSERT_NE(token, nullptr);
    ASSERT_EQ(arrow(me, token, bear), Response::RespOk);
    const int draws = testRng.calls;
    GameEventStorage ges;
    ASSERT_EQ(resolve(me, token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(me->getZones().value(ZoneNames::DECK)->getCards().size(), mine + 1);
    EXPECT_EQ(other->getZones().value(ZoneNames::DECK)->getCards().size(), theirs + 1);
    EXPECT_EQ(count(me, ZoneNames::DECK, "Test Stalker"), 1);
    EXPECT_GE(testRng.calls - draws, mine + theirs) << "both libraries were shuffled";
    ASSERT_EQ(undoResolve(me), Response::RespOk) << "both shuffles are taken back";
    EXPECT_EQ(count(me, ZoneNames::TABLE, "Test Stalker"), 1);
    EXPECT_EQ(count(other, ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(libraryIds(me), mineOrder) << "the order the shuffle replaced is back";
    EXPECT_EQ(libraryIds(other), theirsOrder) << "the order the shuffle replaced is back";
}

TEST_F(ChangeZoneSourceTooTest, GraveyardSourceReturnsWithItsTarget)
{
    startGame();
    Server_Player *me = players[0];
    Server_Card *sand = put(me, "Test Sand", ZoneNames::GRAVE);
    Server_Card *meadow = put(me, "Test Meadow", ZoneNames::GRAVE);
    Server_Card *token = activate(me, sand);
    ASSERT_NE(token, nullptr);
    ASSERT_EQ(arrow(me, token, meadow), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(me, token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(me->getZones().value(ZoneNames::TABLE)->getCards().size(), 2);
    for (const Server_Card *card : me->getZones().value(ZoneNames::TABLE)->getCards()) {
        EXPECT_TRUE(card->getTapped()) << card->getName().toStdString();
    }
    ASSERT_EQ(undoResolve(me), Response::RespOk);
    EXPECT_EQ(count(me, ZoneNames::GRAVE, "Test Sand"), 1);
    EXPECT_EQ(count(me, ZoneNames::GRAVE, "Test Meadow"), 1);
    EXPECT_TRUE(me->getZones().value(ZoneNames::TABLE)->getCards().isEmpty());
}

TEST_F(ChangeZoneSourceTooTest, GraveyardSourceGoneOnlyTheTargetReturns)
{
    startGame();
    Server_Player *me = players[0];
    Server_Card *sand = put(me, "Test Sand", ZoneNames::GRAVE);
    Server_Card *meadow = put(me, "Test Meadow", ZoneNames::GRAVE);
    Server_Card *token = activate(me, sand);
    ASSERT_NE(token, nullptr);
    ASSERT_EQ(arrow(me, token, meadow), Response::RespOk);
    move(me, sand, ZoneNames::EXILE);
    GameEventStorage ges;
    ASSERT_EQ(resolve(me, token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(me, ZoneNames::TABLE, "Test Meadow"), 1);
    EXPECT_EQ(count(me, ZoneNames::EXILE, "Test Sand"), 1);
}

// "Up to one target" from the graveyard: with no target chosen the source still moves (the resolver runs the link
// for its source alone).
TEST_F(ChangeZoneSourceTooTest, UpToOneTargetReturnsOnlyTheSource)
{
    startGame();
    Server_Player *me = players[0];
    Server_Card *squee = put(me, "Test Squee", ZoneNames::GRAVE);
    Server_Card *token = activate(me, squee);
    ASSERT_NE(token, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(me, token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(me, ZoneNames::TABLE, "Test Squee"), 1);
    EXPECT_EQ(count(me, ZoneNames::GRAVE, "Test Squee"), 0);
}

} // namespace
