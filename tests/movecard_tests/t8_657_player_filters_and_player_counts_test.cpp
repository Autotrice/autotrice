/** @file t8_657_player_filters_and_player_counts_test.cpp
 *  @brief T8-657: `EachExistingCounter$` aimed at a permanent-or-player target: a player target gets one more of
 *         each player counter kind it holds, and the resolve undoes as one unit. Made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_cant_target.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_counter.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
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
    {"booster", "Name:Test Booster\nManaCost:G\nTypes:Sorcery\n"
                "A:SP$ PutCounter | ValidTgts$ Permanent,Player | CounterType$ ExistingCounter | "
                "EachExistingCounter$ True | CounterNum$ 1\n"},
    {"remover", "Name:Test Remover\nManaCost:B\nTypes:Sorcery\n"
                "A:SP$ RemoveCounter | ValidTgts$ Creature,Opponent | CounterType$ Any | CounterNum$ 2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    deck.addCard("Test Booster", "main");
    deck.addCard("Test Booster", "main");
    deck.addCard("Test Remover", "main");
    deck.addCard("Test Remover", "main");
    return deck.writeToString_Native().toStdString();
}

class T8657PlayerFiltersAndPlayerCountsTest : public ::testing::Test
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

    static void setCounter(Server_Player *controller, Server_Card *card, const char *type, int value)
    {
        Command_SetCardCounter cmd;
        cmd.set_zone(ZoneNames::TABLE);
        cmd.set_card_id(card->getId());
        cmd.set_counter_type(type);
        cmd.set_counter_value(value);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(controller->cmdSetCardCounter(cmd, rc, ges), Response::RespOk);
    }

    static int countOf(const Server_Card *card, const char *type)
    {
        return card->getCounter(card->counterIdForType(QString::fromLatin1(type)));
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *from, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(from->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(from->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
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

    static QString refusalOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                const Event_GameLogNotice notice = event.GetExtension(Event_GameLogNotice::ext);
                if (notice.notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                    return QString::fromStdString(notice.reason());
                }
            }
        }
        return {};
    }
};

Response::ResponseCode arrowToPlayer(Server_Player *player, const Server_Card *spell, Server_Player *target)
{
    Command_CreateArrow cmd;
    cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
    cmd.set_start_zone(ZoneNames::STACK);
    cmd.set_start_card_id(spell->getId());
    cmd.set_target_player_id(target->getPlayerId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    return player->cmdCreateArrow(cmd, rc, ges);
}

void setPlayerCounter(Server_Player *p, const QString &name, int value)
{
    Command_CreateCounter create;
    create.set_counter_name(name.toStdString());
    create.mutable_counter_color()->set_r(1);
    create.mutable_counter_color()->set_g(1);
    create.mutable_counter_color()->set_b(1);
    create.set_radius(20);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(p->cmdCreateCounter(create, rc, ges), Response::RespOk);
    for (const Server_Counter *counter : p->getCounters()) {
        if (counter->getName() == name) {
            p->changeCounter(counter->getId(), value, ges);
        }
    }
}

int playerCounterValue(const Server_Player *p, const QString &name)
{
    for (const Server_Counter *counter : p->getCounters()) {
        if (counter->getName() == name) {
            return counter->getCount();
        }
    }
    return -1;
}

TEST(T8657PlayerFiltersAndPlayerCountsSupport, PermanentOrPlayerEachExistingCounterIsSupported)
{
    EXPECT_EQ(rules::checkAbilityLink(rules::ScriptAbility::parse(
                  QStringLiteral("SP$ PutCounter | ValidTgts$ Permanent,Player | CounterType$ ExistingCounter | "
                                 "EachExistingCounter$ True | CounterNum$ 1"))),
              QStringList{});
}

TEST(T8657PlayerFiltersAndPlayerCountsSupport, RemoveAnyKindFromPermanentOrOpponentIsSupported)
{
    EXPECT_EQ(rules::checkAbilityLink(rules::ScriptAbility::parse(QStringLiteral(
                  "SP$ RemoveCounter | ValidTgts$ Artifact,Creature,Planeswalker,Opponent | CounterType$ Any | "
                  "CounterNum$ 5 | UpTo$ True"))),
              QStringList{});
    EXPECT_EQ(rules::checkAbilityLink(rules::ScriptAbility::parse(QStringLiteral(
                  "DB$ RemoveCounter | ValidTgts$ Permanent.Other,Opponent | CounterType$ Any | CounterNum$ 1"))),
              QStringList{});
}

TEST(T8657PlayerFiltersAndPlayerCountsSupport, RemoveFromPlayerStillRefusesMultipleTargets)
{
    EXPECT_NE(rules::checkAbilityLink(rules::ScriptAbility::parse(QStringLiteral(
                  "SP$ RemoveCounter | ValidTgts$ Creature,Opponent | CounterType$ Any | CounterNum$ 2 | "
                  "TargetMax$ 2"))),
              QStringList{});
}

TEST_F(T8657PlayerFiltersAndPlayerCountsTest, TargetedPlayerGetsOneMoreOfEachCounterKindAndUndoes)
{
    startGame();
    setPlayerCounter(players[1], QStringLiteral("energy"), 2);
    setPlayerCounter(players[1], QStringLiteral("experience"), 1);
    Server_Card *spell = put(players[0], "Test Booster", ZoneNames::STACK);
    ASSERT_EQ(arrowToPlayer(players[0], spell, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(playerCounterValue(players[1], QStringLiteral("energy")), 3);
    EXPECT_EQ(playerCounterValue(players[1], QStringLiteral("experience")), 2);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(playerCounterValue(players[1], QStringLiteral("energy")), 2);
    EXPECT_EQ(playerCounterValue(players[1], QStringLiteral("experience")), 1);
}

TEST_F(T8657PlayerFiltersAndPlayerCountsTest, TargetedPlayerWithoutCountersDoesNothing)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Booster", ZoneNames::STACK);
    ASSERT_EQ(arrowToPlayer(players[0], spell, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(playerCounterValue(players[1], QStringLiteral("energy")), -1);
}

TEST_F(T8657PlayerFiltersAndPlayerCountsTest, TargetedPermanentStillGetsOneMoreOfEachKind)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    setCounter(players[0], bear, "+1/+1", 2);
    Server_Card *spell = put(players[0], "Test Booster", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(countOf(bear, "+1/+1"), 3);
}

TEST_F(T8657PlayerFiltersAndPlayerCountsTest, TargetedPlayerGetsOneMorePoisonCounterCreatedByName)
{
    startGame();
    // The poison counter is made by cmdCreateCounter, which never updates poisonCounterId.
    setPlayerCounter(players[1], QStringLiteral("poison"), 2);
    Server_Card *spell = put(players[0], "Test Booster", ZoneNames::STACK);
    ASSERT_EQ(arrowToPlayer(players[0], spell, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(playerCounterValue(players[1], QStringLiteral("poison")), 3);
}

TEST_F(T8657PlayerFiltersAndPlayerCountsTest, AnyKindRemovalTakesFromTargetedOpponentAndUndoes)
{
    startGame();
    setPlayerCounter(players[1], QStringLiteral("energy"), 5);
    Server_Card *spell = put(players[0], "Test Remover", ZoneNames::STACK);
    ASSERT_EQ(arrowToPlayer(players[0], spell, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(playerCounterValue(players[1], QStringLiteral("energy")), 3);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(playerCounterValue(players[1], QStringLiteral("energy")), 5);
}

TEST_F(T8657PlayerFiltersAndPlayerCountsTest, AnyKindRemovalTakesOnlyWhatThePlayerHolds)
{
    startGame();
    setPlayerCounter(players[1], QStringLiteral("energy"), 1);
    Server_Card *spell = put(players[0], "Test Remover", ZoneNames::STACK);
    ASSERT_EQ(arrowToPlayer(players[0], spell, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(playerCounterValue(players[1], QStringLiteral("energy")), 0);
}

TEST_F(T8657PlayerFiltersAndPlayerCountsTest, AnyKindRemovalRefusesTargetingYourself)
{
    startGame();
    setPlayerCounter(players[0], QStringLiteral("energy"), 5);
    Server_Card *spell = put(players[0], "Test Remover", ZoneNames::STACK);
    ASSERT_EQ(arrowToPlayer(players[0], spell, players[0]), Response::RespOk);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_EQ(playerCounterValue(players[0], QStringLiteral("energy")), 5);
}

TEST_F(T8657PlayerFiltersAndPlayerCountsTest, AnyKindRemovalStillTakesFromATargetedPermanent)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    setCounter(players[1], bear, "+1/+1", 3);
    Server_Card *spell = put(players[0], "Test Remover", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(countOf(bear, "+1/+1"), 1);
}

} // namespace

// Library-search restrictions and chosen-card-type player protection, on the real Forge scripts. A namespace of
// their own: they use a different server fixture from the counter tests above.
namespace search_restrictions
{

namespace
{

class LowestRng : public RNG_Abstract
{
public:
    int calls = 0;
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

const char *kScripts[][2] = {
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"all_search", "Name:Test Everyone Searches\nManaCost:B\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Library | "
                   "Destination$ Hand | ChangeType$ Card | ChangeNum$ 1 | DefinedPlayer$ Player\n"},
    {"burn", "Name:Test Everyone Burns\nManaCost:R\nTypes:Sorcery\n"
             "A:SP$ DealDamage | Defined$ Player | NumDmg$ 3\n"},
    // A random take remembers a library card without searching; the second link says what picking it is.
    {"pick_looking", "Name:Test Pick Looking\nManaCost:G\nTypes:Sorcery\n"
                     "A:SP$ ChangeZone | Origin$ Library | Destination$ Library | ChangeType$ Card | AtRandom$ True | "
                     "RememberChanged$ True | Shuffle$ False | SubAbility$ DBTake\n"
                     "SVar:DBTake:DB$ ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Card.IsRemembered "
                     "| Mandatory$ True | Shuffle$ False\n"},
    {"pick_nolooking", "Name:Test Pick Without Looking\nManaCost:G\nTypes:Sorcery\n"
                       "A:SP$ ChangeZone | Origin$ Library | Destination$ Library | ChangeType$ Card | AtRandom$ True "
                       "| RememberChanged$ True | Shuffle$ False | SubAbility$ DBTake\n"
                       "SVar:DBTake:DB$ ChangeZone | Origin$ Library | Destination$ Hand | "
                       "ChangeType$ Card.IsRemembered | Mandatory$ True | NoLooking$ True | Shuffle$ False\n"},
    {"pick_defined", "Name:Test Move Remembered\nManaCost:G\nTypes:Sorcery\n"
                     "A:SP$ ChangeZone | Origin$ Library | Destination$ Library | ChangeType$ Card | AtRandom$ True | "
                     "RememberChanged$ True | Shuffle$ False | SubAbility$ DBTake\n"
                     "SVar:DBTake:DB$ ChangeZone | Defined$ Remembered | Origin$ Library | Destination$ Hand\n"},
};

const char *kRealScripts[][2] = {
    {"s/serras_emissary.txt", "Serra's Emissary"},
    {"l/lightning_bolt.txt", "Lightning Bolt"},
    {"m/mindlock_orb.txt", "Mindlock Orb"},
    {"a/aven_mindcensor.txt", "Aven Mindcensor"},
    {"a/ashiok_dream_render.txt", "Ashiok, Dream Render"},
    {"s/stranglehold.txt", "Stranglehold"},
    {"d/demonic_tutor.txt", "Demonic Tutor"},
    {"a/archivist_of_oghma.txt", "Archivist of Oghma"},
    {"c/cultivate.txt", "Cultivate"},
};

/// The real script of @p file ("r/rakdos_charm.txt"), or an empty string (FORGE_CARDSFOLDER unset).
QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

Event_PromptRequest requestOf(const GameEventStorage &ges)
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

std::string makeDeck()
{
    DeckList deck;
    for (const auto &[file, name] : kRealScripts) {
        deck.addCard(name, "main");
    }
    deck.addCard("Test Everyone Searches", "main");
    deck.addCard("Test Everyone Burns", "main");
    deck.addCard("Test Pick Looking", "main");
    deck.addCard("Test Pick Without Looking", "main");
    deck.addCard("Test Move Remembered", "main");
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class PlayerFilterTest : public ::testing::Test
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

    void startGame(bool commander = false, bool automate = true)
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
                          .commanderRules = commander,
                          .automateCardEffects = automate};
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

    static void move(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        CardToMove cardToMove;
        cardToMove.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, zone(player, from), {&cardToMove}, zone(player, to), 0, 0), Response::RespOk);
    }

    static Server_Counter *counter(Server_Player *player, const QString &name)
    {
        for (Server_Counter *c : player->getCounters()) {
            if (c->getName() == name) {
                return c;
            }
        }
        return nullptr;
    }

    static int pool(Server_Player *player, const QString &name)
    {
        const Server_Counter *c = counter(player, name);
        return c ? c->getCount() : -1;
    }

    static void setPool(Server_Player *player, const QString &name, int value)
    {
        Server_Counter *c = counter(player, name);
        ASSERT_NE(c, nullptr);
        ASSERT_TRUE(c->setCount(value) || c->getCount() == value);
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

    static int handSize(Server_Player *player)
    {
        return zone(player, ZoneNames::HAND)->getCards().size();
    }
};

#define CAST(spell, name, p)                                                                                           \
    Server_Card *spell = put(p, name, ZoneNames::STACK);                                                               \
    ASSERT_NE(spell, nullptr)

QStringList deckNames(Server_Player *player)
{
    QStringList names;
    for (const Server_Card *card : player->getZones().value(ZoneNames::DECK)->getCards()) {
        names.append(card->getName() + QLatin1Char('#') + QString::number(card->getId()));
    }
    return names;
}

int offeredTriggers(Server_Player *player)
{
    int n = 0;
    for (const Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
        n += card->isOfferedTrigger() ? 1 : 0;
    }
    return n;
}

class SearchRestrictionTest : public PlayerFilterTest
{
protected:
    void SetUp() override
    {
        PlayerFilterTest::SetUp();
        if (realScript("m/mindlock_orb.txt").isEmpty()) {
            GTEST_SKIP() << "FORGE_CARDSFOLDER unset";
        }
    }

    /// A resolves Demonic Tutor; returns the number of cards the search offers (0: it asked nothing).
    int tutorOptions(GameEventStorage &ges)
    {
        Server_Card *spell = put(players[0], "Demonic Tutor", ZoneNames::STACK);
        EXPECT_EQ(resolve(players[0], spell, ges), Response::RespOk);
        return requestOf(ges).prompt().options_size();
    }

    /// Resolves @p name for A through the command path (which puts noted triggers on the stack), taking the first
    /// option of every prompt. Returns the library-search log lines.
    QStringList resolveByCommand(const QString &name)
    {
        Server_Card *spell = put(players[0], name, ZoneNames::STACK);
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(spell ? spell->getId() : -1);
        QStringList log;
        for (int step = 0; step < 8; ++step) {
            ResponseContainer rc(0);
            GameEventStorage ges;
            EXPECT_EQ(players[0]->processGameCommand(command, rc, ges), Response::RespOk) << name.toStdString();
            for (const auto *item : ges.getGameEventList()) {
                const GameEvent &event = item->getGameEvent();
                if (event.HasExtension(Event_GameLogNotice::ext) &&
                    event.GetExtension(Event_GameLogNotice::ext).notice_type() ==
                        Event_GameLogNotice::LIBRARY_SEARCHED) {
                    log.append(QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason()));
                }
            }
            const Event_PromptRequest request = requestOf(ges);
            ges.sendToGame(game);
            if (!game->getPendingResolve()) {
                return log;
            }
            command.Clear();
            auto *response = command.MutableExtension(Command_PromptResponse::ext);
            response->set_prompt_id(request.prompt().prompt_id());
            response->add_option(0);
        }
        ADD_FAILURE() << "still asking: " << name.toStdString();
        return log;
    }

    static int landsOnTable(Server_Player *player)
    {
        int n = 0;
        for (const Server_Card *card : zone(player, ZoneNames::TABLE)->getCards()) {
            n += card->getName() == QLatin1String("Forest") ? 1 : 0;
        }
        return n;
    }
};

TEST(T8657Support, SearchRestrictionScriptsAreRead)
{
    for (const char *file : {"m/mindlock_orb.txt", "a/aven_mindcensor.txt", "a/ashiok_dream_render.txt",
                             "s/stranglehold.txt", "s/serras_emissary.txt"}) {
        const QString text = realScript(file);
        if (text.isEmpty()) {
            GTEST_SKIP() << "FORGE_CARDSFOLDER unset";
        }
        const rules::CardScript script = rules::CardScript::parse(text);
        const rules::FaceSupport support = rules::checkSupport(script.faces.first());
        EXPECT_EQ(support.vetoReasons, QStringList()) << file;
        for (const auto &ability : support.abilities) {
            EXPECT_EQ(ability.reasons, QStringList()) << file;
        }
    }
}

TEST_F(SearchRestrictionTest, MindlockOrbStopsTheSearchButNotTheShuffleAndUndoes)
{
    startGame();
    ASSERT_NE(put(players[1], "Mindlock Orb"), nullptr);
    Server_Card *spell = put(players[0], "Demonic Tutor", ZoneNames::STACK);
    const QStringList before = deckNames(players[0]);
    const int hand = handSize(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(requestOf(ges).prompt().options_size(), 0) << "a player who can't search is offered nothing";
    EXPECT_EQ(handSize(players[0]), hand);
    EXPECT_EQ(deckNames(players[0]).size(), before.size());
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(deckNames(players[0]), before) << "the shuffle is undone";
    EXPECT_EQ(spell->getZone()->getName(), QString(ZoneNames::STACK));
}

TEST_F(SearchRestrictionTest, AvenMindcensorLimitsOpponentsToTheTopFour)
{
    startGame();
    ASSERT_NE(put(players[1], "Aven Mindcensor"), nullptr);
    Server_Card *spell = put(players[0], "Demonic Tutor", ZoneNames::STACK);
    QList<int> topFour;
    for (const Server_Card *card : zone(players[0], ZoneNames::DECK)->getCards().mid(0, 4)) {
        topFour.append(card->getId());
    }
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const auto request = requestOf(ges);
    ASSERT_EQ(request.prompt().options_size(), 4);
    for (int i = 0; i < 4; ++i) {
        EXPECT_TRUE(topFour.contains(request.prompt().options(i).card().id()))
            << request.prompt().options(i).card().id() << " top: " << topFour.value(0) << topFour.value(1)
            << topFour.value(2) << topFour.value(3);
    }
    GameEventStorage done;
    const int hand = handSize(players[0]);
    ASSERT_EQ(answer(players[0], request.prompt().prompt_id(), {3}, done), Response::RespOk);
    ASSERT_EQ(handSize(players[0]), hand + 1);
    EXPECT_TRUE(topFour.contains(zone(players[0], ZoneNames::HAND)->getCards().last()->getId()));
}

TEST_F(SearchRestrictionTest, AvenMindcensorLimitsASplitSearchToTheTopFour)
{
    startGame();
    ASSERT_NE(put(players[1], "Aven Mindcensor"), nullptr);
    // One basic land among the top four, the rest of them not.
    Server_Card *forest = put(players[0], "Forest", ZoneNames::HAND);
    ASSERT_NE(forest, nullptr);
    move(players[0], forest, ZoneNames::HAND, ZoneNames::DECK);
    QList<int> topFour;
    for (const Server_Card *card : zone(players[0], ZoneNames::DECK)->getCards().mid(0, 4)) {
        topFour.append(card->getId());
    }
    resolveByCommand("Cultivate");
    ASSERT_EQ(landsOnTable(players[0]), 1);
    for (const Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
        if (card->getName() == QLatin1String("Forest")) {
            EXPECT_TRUE(topFour.contains(card->getId())) << card->getId();
        }
    }
}

TEST_F(SearchRestrictionTest, AvenMindcensorLeavesItsControllerAlone)
{
    startGame();
    ASSERT_NE(put(players[0], "Aven Mindcensor"), nullptr);
    GameEventStorage ges;
    EXPECT_GT(tutorOptions(ges), 4);
}

TEST_F(SearchRestrictionTest, AshiokStopsAnOpponentsOwnSpell)
{
    startGame();
    ASSERT_NE(put(players[1], "Ashiok, Dream Render"), nullptr);
    GameEventStorage ges;
    EXPECT_EQ(tutorOptions(ges), 0);
}

TEST_F(SearchRestrictionTest, AshiokLeavesItsControllersSpellsAlone)
{
    startGame();
    ASSERT_NE(put(players[0], "Ashiok, Dream Render"), nullptr);
    GameEventStorage ges;
    EXPECT_GT(tutorOptions(ges), 4);
}

TEST_F(SearchRestrictionTest, AshiokLetsAnotherPlayersSpellMakeItsControllerSearch)
{
    // B controls Ashiok; A's spell makes everyone search. A can't (A's own spell); B can.
    startGame();
    ASSERT_NE(put(players[1], "Ashiok, Dream Render"), nullptr);
    Server_Card *spell = put(players[0], "Test Everyone Searches", ZoneNames::STACK);
    const int handA = handSize(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_GT(requestOf(ges).prompt().options_size(), 4) << "the only prompt is B's whole library";
    GameEventStorage other;
    Server_Player *b = players[1];
    ASSERT_TRUE(game->getPendingResolve());
    EXPECT_EQ(game->getPendingResolve()->responderId, b->getPlayerId());
    EXPECT_EQ(handSize(players[0]), handA);
}

TEST_F(SearchRestrictionTest, StrangleholdStopsOpponentsSearching)
{
    startGame();
    ASSERT_NE(put(players[1], "Stranglehold"), nullptr);
    GameEventStorage ges;
    EXPECT_EQ(tutorOptions(ges), 0);
}

TEST_F(SearchRestrictionTest, ABlockedSearchIsNotASearchForTriggers)
{
    startGame();
    ASSERT_NE(put(players[1], "Archivist of Oghma"), nullptr);
    ASSERT_NE(put(players[1], "Mindlock Orb"), nullptr);
    const QStringList log = resolveByCommand("Demonic Tutor");
    EXPECT_EQ(offeredTriggers(players[1]), 0);
    ASSERT_EQ(log.size(), 1);
    EXPECT_TRUE(log.first().contains("can't search")) << log.first().toStdString();
}

TEST_F(SearchRestrictionTest, ABlockedSplitSearchMovesNothingAndIsNoSearchOnAnyLink)
{
    startGame();
    ASSERT_NE(put(players[1], "Archivist of Oghma"), nullptr);
    ASSERT_NE(put(players[1], "Mindlock Orb"), nullptr);
    const int hand = handSize(players[0]);
    const int library = int(zone(players[0], ZoneNames::DECK)->getCards().size());
    resolveByCommand("Cultivate");
    EXPECT_EQ(offeredTriggers(players[1]), 0);
    EXPECT_EQ(landsOnTable(players[0]), 0);
    EXPECT_LE(handSize(players[0]), hand);
    EXPECT_GE(int(zone(players[0], ZoneNames::DECK)->getCards().size()), library - 1); // Cultivate itself may be drawn
}

TEST_F(SearchRestrictionTest, ASplitSearchIsOneSearch)
{
    startGame();
    ASSERT_NE(put(players[1], "Archivist of Oghma"), nullptr);
    resolveByCommand("Cultivate");
    EXPECT_EQ(landsOnTable(players[0]), 1);
    EXPECT_EQ(offeredTriggers(players[1]), 1);
}

TEST_F(SearchRestrictionTest, ALaterLinkThatSearchesIsRestrictedToo)
{
    startGame();
    ASSERT_NE(put(players[1], "Archivist of Oghma"), nullptr);
    ASSERT_NE(put(players[1], "Mindlock Orb"), nullptr);
    Server_Card *spell = put(players[0], "Test Pick Looking", ZoneNames::STACK);
    const int hand = handSize(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), hand) << "the second link searches, which is forbidden";
}

TEST_F(SearchRestrictionTest, ALaterLinkWithoutLookingIsNoSearch)
{
    startGame();
    ASSERT_NE(put(players[1], "Archivist of Oghma"), nullptr);
    ASSERT_NE(put(players[1], "Mindlock Orb"), nullptr);
    const int hand = handSize(players[0]);
    resolveByCommand("Test Pick Without Looking");
    EXPECT_EQ(handSize(players[0]), hand + 1) << "moving an already known card is allowed";
    EXPECT_EQ(offeredTriggers(players[1]), 0);
}

TEST_F(SearchRestrictionTest, MovingRememberedCardsIsNoSearch)
{
    startGame();
    ASSERT_NE(put(players[1], "Archivist of Oghma"), nullptr);
    const int hand = handSize(players[0]);
    resolveByCommand("Test Move Remembered");
    EXPECT_EQ(handSize(players[0]), hand + 1);
    EXPECT_EQ(offeredTriggers(players[1]), 0);
}

TEST_F(SearchRestrictionTest, StrangleholdLeavesItsControllerAlone)
{
    startGame();
    ASSERT_NE(put(players[0], "Stranglehold"), nullptr);
    GameEventStorage ges;
    EXPECT_GT(tutorOptions(ges), 4);
}

TEST_F(SearchRestrictionTest, AnUnblockedSearchOffersTheSearchTrigger)
{
    startGame();
    ASSERT_NE(put(players[1], "Archivist of Oghma"), nullptr);
    GameEventStorage ges;
    ASSERT_GT(tutorOptions(ges), 0);
    GameCommand command; // through the command path, which puts the noted triggers on the stack
    auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
    cmd->set_prompt_id(requestOf(ges).prompt().prompt_id());
    cmd->add_option(0);
    ResponseContainer rc(0);
    GameEventStorage done;
    ASSERT_EQ(players[0]->processGameCommand(command, rc, done), Response::RespOk);
    done.sendToGame(game);
    EXPECT_EQ(offeredTriggers(players[1]), 1) << "the control case for the test above";
}

TEST_F(SearchRestrictionTest, SerrasEmissaryProtectsItsControllerFromTheChosenCardType)
{
    const auto script = realScript("s/serras_emissary.txt");
    EXPECT_FALSE(checkSupport(rules::CardScript::parse(script).faces.first()).vetoReasons.join(' ').contains("valid:"));

    startGame();
    Server_Card *angel = put(players[1], "Serra's Emissary");
    ASSERT_NE(angel, nullptr);
    CAST(bolt, "Lightning Bolt", players[0]);
    const auto refusal = [&] {
        return serverrules::cantTargetPlayerRefusal(game, server.library, players[0], bolt, players[1]);
    };
    angel->setChosenType(QStringLiteral("Creature"));
    EXPECT_TRUE(refusal().isEmpty()) << "an instant is not a creature";
    angel->setChosenType(QStringLiteral("Instant"));
    EXPECT_FALSE(refusal().isEmpty());
    EXPECT_TRUE(serverrules::cantTargetPlayerRefusal(game, server.library, players[0], bolt, players[0]).isEmpty())
        << "only its controller";
}

TEST_F(SearchRestrictionTest, SerrasEmissaryPreventsDamageFromTheChosenCardType)
{
    startGame();
    Server_Card *angel = put(players[1], "Serra's Emissary");
    ASSERT_NE(angel, nullptr);
    angel->setChosenType(QStringLiteral("Sorcery"));
    const int mine = players[0]->getLifeTotal();
    const int theirs = players[1]->getLifeTotal();
    resolveByCommand("Test Everyone Burns");
    EXPECT_EQ(players[0]->getLifeTotal(), mine - 3);
    EXPECT_EQ(players[1]->getLifeTotal(), theirs);
}

} // namespace
} // namespace search_restrictions
