/** @file damage_exile_test.cpp
 *  @brief DAMAGE-PARAMS: `ReplaceDyingDefined$` on DealDamage / DamageAll (Agate Assault, Anger of the Gods,
 *         Annihilating Fire). The mark is an EndOfTurnBuff::exileIfDies: server-only, undone with the resolve.
 *         Real Forge scripts are read from FORGE_CARDSFOLDER; those tests skip when it is unset.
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
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QProcessEnvironment>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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
    using Server::addRoom;
    rules::CardScriptLibrary library;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"golem", "Name:Test Golem\nManaCost:4\nTypes:Creature Golem\nPT:4/4\n"},
    {"wolf", "Name:Test Wolf\nManaCost:1 G\nTypes:Creature Wolf\nPT:3/3\n"},
    {"doom", "Name:Test Doom\nManaCost:1 B\nTypes:Instant\nA:SP$ Destroy | ValidTgts$ Creature\n"},
    {"relic", "Name:Test Relic\nManaCost:2\nTypes:Artifact\n"},
    {"suffix", "Name:Test Suffix\nManaCost:R\nTypes:Instant\nA:SP$ Pump | ValidTgts$ Permanent | NumAtt$ +1 | "
               "ReplaceDyingDefined$ ThisTargetedCard.Creature\n"},
};

/// Real Forge scripts (FORGE_CARDSFOLDER), by file; the tests skip when it is unset.
const char *kRealCards[] = {"a/agate_assault.txt", "a/anger_of_the_gods.txt", "a/annihilating_fire.txt"};
const char *kRealNames[] = {"Agate Assault", "Anger of the Gods", "Annihilating Fire"};

QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 6; ++i) {
        for (const char *name : {"Test Bear", "Test Golem", "Test Wolf", "Test Doom", "Test Relic",
                                 "Test Suffix"}) {
            deck.addCard(name, "main");
        }
    }
    if (!realScript(kRealCards[0]).isEmpty()) {
        for (const char *name : kRealNames) {
            for (int i = 0; i < 3; ++i) {
                deck.addCard(name, "main");
            }
        }
    }
    return deck.writeToString_Native().toStdString();
}

class DamageExileTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room *room = nullptr;
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        room = new Server_Room(0, 0, "", "", "", "", false, "", {}, &server);
        server.addRoom(room);
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        for (const char *file : kRealCards) {
            if (const QString text = realScript(file); !text.isEmpty()) {
                server.library.addScript(file, text);
            }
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

    void startGame(bool automate = true)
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
                          .automateCardEffects = automate};
        game = new Server_Game(config, room);
        room->addGame(game);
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

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

} // namespace

namespace
{
Event_PromptRequest requestOf(const GameEventStorage &ges)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_PromptRequest::ext)) {
            return event.GetExtension(Event_PromptRequest::ext);
        }
    }
    return {};
}

class ExileTest : public DamageExileTest
{
protected:
    bool haveReal() const
    {
        return !realScript(kRealCards[0]).isEmpty();
    }

    /// Puts @p spellName on the stack, aims it at @p target (if any), resolves it and answers a mode prompt with @p
    /// mode.
    void cast(Server_Player *p, const QString &spellName, Server_ArrowTarget *target, int mode = -1)
    {
        Server_Card *spell = put(p, spellName, ZoneNames::STACK);
        ASSERT_NE(spell, nullptr);
        if (target) {
            ASSERT_EQ(arrow(p, spell, target), Response::RespOk);
        }
        GameEventStorage ges;
        ASSERT_EQ(resolve(p, spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
        if (mode >= 0) {
            const Event_PromptRequest ask = requestOf(ges);
            ASSERT_EQ(ask.prompt().kind(), ServerInfo_Prompt::PICK_MODE);
            Command_PromptResponse cmd;
            cmd.set_prompt_id(ask.prompt().prompt_id());
            cmd.add_option(static_cast<unsigned>(mode));
            ResponseContainer rc(0);
            GameEventStorage ges2;
            ASSERT_EQ(p->cmdPromptResponse(cmd, rc, ges2), Response::RespOk) << refusalOf(ges2).toStdString();
        }
    }
};
} // namespace

TEST_F(ExileTest, SupportCheckReadsTheParameter)
{
    for (const char *line : {"DB$ DealDamage | ValidTgts$ Creature | NumDmg$ 4 | ReplaceDyingDefined$ Targeted",
                             "DB$ DealDamage | ValidTgts$ Any | NumDmg$ 3 | ReplaceDyingDefined$ ThisTargetedCard.Creature",
                             "DB$ DealDamage | ValidTgts$ Any | NumDmg$ 3 | RememberDamaged$ True | "
                             "ReplaceDyingDefined$ Remembered.Creature",
                             "SP$ DamageAll | ValidCards$ Creature | NumDmg$ 3 | RememberDamaged$ True | "
                             "ReplaceDyingDefined$ Remembered"}) {
        EXPECT_TRUE(
            rules::checkAbilityLink(rules::ScriptAbility::parse(QString::fromLatin1(line)), false, nullptr).isEmpty())
            << line;
    }
    // Remembered without RememberDamaged, and Targeted without a target, name nothing the server can read.
    EXPECT_FALSE(
        rules::checkAbilityLink(
            rules::ScriptAbility::parse("DB$ DealDamage | Defined$ You | NumDmg$ 1 | ReplaceDyingDefined$ Remembered"),
            false, nullptr)
            .isEmpty());
    EXPECT_FALSE(
        rules::checkAbilityLink(
            rules::ScriptAbility::parse("DB$ DealDamage | Defined$ Self | NumDmg$ 1 | ReplaceDyingDefined$ Targeted"),
            false, nullptr)
            .isEmpty());
}

TEST_F(ExileTest, RememberDamagedFillsTheRememberedList)
{
    auto reasonsFor = [](const QString &abilities) {
        rules::CardScriptLibrary library;
        library.addScript("x", ("Name:Test Spell\nManaCost:R\nTypes:Instant\n" + abilities).toUtf8().constData());
        const auto lookup = library.find(QStringLiteral("Test Spell"));
        if (!lookup) {
            return QStringList{QStringLiteral("no script")};
        }
        const rules::FaceSupport support = rules::checkSupport(lookup.script->faces[lookup.face]);
        QStringList reasons = support.vetoReasons;
        for (const rules::AbilitySupport &a : support.abilities) {
            reasons += a.reasons;
        }
        return reasons;
    };
    // DR2g: RememberDamaged$ True fills the Remembered list, so it needs no ReplaceDyingDefined$ and a later link
    // may read it.
    EXPECT_TRUE(reasonsFor("A:SP$ DamageAll | ValidCards$ Creature | NumDmg$ 1 | RememberDamaged$ True\n").isEmpty());
    EXPECT_TRUE(reasonsFor("A:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 1 | RememberDamaged$ True | "
                           "ReplaceDyingDefined$ Remembered | SubAbility$ B\n"
                           "SVar:B:DB$ Pump | Defined$ Remembered | NumAtt$ 1\n")
                    .isEmpty());
    // The supported shape still passes.
    EXPECT_TRUE(
        reasonsFor("A:SP$ DamageAll | ValidCards$ Creature | NumDmg$ 3 | RememberDamaged$ True | "
                   "ReplaceDyingDefined$ Remembered | SubAbility$ C\nSVar:C:DB$ Cleanup | ClearRemembered$ True\n")
            .isEmpty());
}

TEST_F(ExileTest, TheCreatureSuffixMarksOnlyCreatures)
{
    startGame();
    auto marked = [&] {
        for (const auto &buff : game->getEotBuffs()) {
            if (buff.exileIfDies) {
                return true;
            }
        }
        return false;
    };
    Server_Card *relic = put(players[1], "Test Relic", ZoneNames::TABLE);
    cast(players[0], "Test Suffix", relic);
    EXPECT_FALSE(marked()) << "an artifact target is not a creature";
    Server_Card *golem = put(players[1], "Test Golem", ZoneNames::TABLE);
    cast(players[0], "Test Suffix", golem);
    EXPECT_TRUE(marked()) << "a creature target is still marked";
}

TEST_F(ExileTest, AgateAssaultExilesALethallyDamagedCreatureAndUndoReturnsIt)
{
    if (!haveReal()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    Server_Card *golem = put(players[1], "Test Golem", ZoneNames::TABLE);
    cast(players[0], "Agate Assault", golem, 0);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Golem"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Golem"), 0);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Golem"), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Golem"), 0);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Golem"), 1);
    EXPECT_TRUE(game->getEotBuffs().isEmpty()) << "undo removes the mark";
}

TEST_F(ExileTest, AngerOfTheGodsExilesTheDeadAndMarksTheSurvivors)
{
    if (!haveReal()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Wolf", ZoneNames::TABLE);
    put(players[1], "Test Golem", ZoneNames::TABLE);
    cast(players[0], "Anger of the Gods", nullptr);
    EXPECT_EQ(count(players[0], ZoneNames::EXILE, "Test Bear"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Wolf"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Bear") + count(players[1], ZoneNames::GRAVE, "Test Wolf"), 0);
    // The 4/4 lives with 3 damage and the mark; a later death this turn exiles it too.
    Server_Card *golem = put(players[1], "Test Golem", ZoneNames::TABLE); // a fresh one is not marked
    ASSERT_NE(golem, nullptr);
    ASSERT_FALSE(game->getEotBuffs().isEmpty());
    Server_Card *marked = nullptr;
    for (Server_Card *c : players[1]->getZones().value(ZoneNames::TABLE)->getCards()) {
        if (c->getName() == "Test Golem" && c->getDamage() == 3) {
            marked = c;
        }
    }
    ASSERT_NE(marked, nullptr);
    cast(players[0], "Test Doom", marked);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Golem"), 1)
        << "the marked survivor dies later this turn: exiled";
    // The fresh golem, never damaged, still dies normally.
    cast(players[0], "Test Doom", golem);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Golem"), 1);
}

TEST_F(ExileTest, TheMarkLapsesAtTheEndOfTheTurn)
{
    if (!haveReal()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    Server_Card *golem = put(players[1], "Test Golem", ZoneNames::TABLE);
    cast(players[0], "Anger of the Gods", nullptr);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    game->setActivePlayer(1);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    cast(players[0], "Test Doom", golem);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Golem"), 1) << "next turn it dies as usual";
}

TEST_F(ExileTest, AnnihilatingFireOnAPlayerMarksNothingAndOnACreatureExiles)
{
    if (!haveReal()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    cast(players[0], "Annihilating Fire", players[1]);
    EXPECT_EQ(life(players[1]), 37);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    Server_Card *wolf = put(players[1], "Test Wolf", ZoneNames::TABLE);
    cast(players[0], "Annihilating Fire", wolf);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Wolf"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Wolf"), 0);
}

TEST_F(ExileTest, TheMarkSurvivesAPlayerDisconnectAndRejoin)
{
    if (!haveReal()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    Server_Card *golem = put(players[1], "Test Golem", ZoneNames::TABLE);
    cast(players[0], "Anger of the Gods", nullptr);
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    players[1]->disconnectClient(uis[1]);
    QuietUserInterface back(&server, users[1]);
    ResponseContainer rc(1);
    back.joinPersistentGames(rc);
    EXPECT_EQ(players[1]->getUserInterface(), &back);
    ASSERT_EQ(game->getEotBuffs().size(), 1) << "the mark is server-only game state";
    cast(players[0], "Test Doom", golem);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Golem"), 1);
    players[1]->disconnectClient(&back);
}

TEST_F(ExileTest, AutomationOffMarksNothing)
{
    if (!haveReal()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame(false);
    put(players[1], "Test Golem", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Anger of the Gods", ZoneNames::STACK);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Golem"), 1);
}
