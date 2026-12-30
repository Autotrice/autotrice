/** @file values_in_comparisons_test.cpp
 *  @brief D4: Named and computed values in stat comparisons: D4: Named and computed values in stat comparisons
 *         Uses made-up scripts only.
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
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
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
    {"ogre", "Name:Test Ogre\nManaCost:3 R\nTypes:Creature Ogre\nPT:4/4\n"},
    // Meltdown-shaped with a named SVar: destroy every creature whose mana value is at most Foo (the caster's
    // creatures).
    {"melt", "Name:Test Melt\nManaCost:R\nTypes:Sorcery\nA:SP$ DestroyAll | ValidCards$ Creature.cmcLEFoo\n"
             "SVar:Foo:Count$ValidBattlefield Creature.YouCtrl\n"},
    // J5b: the same count read through SVar Y (cmcLEY / cmcEQY) and SVar X (cmcEQX).
    {"yle", "Name:Test Yle\nManaCost:R\nTypes:Sorcery\nA:SP$ DestroyAll | ValidCards$ Creature.cmcLEY\n"
            "SVar:Y:Count$ValidBattlefield Creature.YouCtrl\n"},
    {"yeq", "Name:Test Yeq\nManaCost:R\nTypes:Sorcery\nA:SP$ DestroyAll | ValidCards$ Creature.cmcEQY\n"
            "SVar:Y:Count$ValidBattlefield Creature.YouCtrl\n"},
    {"xeq", "Name:Test Xeq\nManaCost:R\nTypes:Sorcery\nA:SP$ DestroyAll | ValidCards$ Creature.cmcEQX\n"
            "SVar:X:Count$ValidBattlefield Creature.YouCtrl\n"},
    {"noy", "Name:Test Noy\nManaCost:R\nTypes:Sorcery\nA:SP$ DestroyAll | ValidCards$ Creature.cmcLEY\n"},
    // Celestial Convergence shaped: the player with the highest life total wins.
    {"champion", "Name:Test Champion\nManaCost:U\nTypes:Sorcery\nA:SP$ WinsGame | Defined$ Player.lifeEQX\n"
                 "SVar:X:PlayerCountPlayers$HighestLifeTotal\n"},
    // C1-5: the same win, gated on nobody tying for the highest life total (Celestial Convergence shaped).
    {"tiegate", "Name:Test Tiegate\nManaCost:U\nTypes:Sorcery\nA:SP$ WinsGame | Defined$ Player.lifeEQX | "
                "ConditionCheckSVar$ NumTop | ConditionSVarCompare$ LT2\n"
                "SVar:X:PlayerCountPlayers$HighestLifeTotal\nSVar:NumTop:PlayerCountPlayers$TiedForHighestLife\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Ogre", "Test Melt", "Test Yle", "Test Yeq", "Test Xeq", "Test Noy",
                             "Test Champion", "Test Tiegate"}) {
        for (int i = 0; i < 5; ++i) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class ValuesInComparisonsTest : public ::testing::Test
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

    static bool hasGameEndNotice(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::GAME_END_EFFECT) {
                return true;
            }
        }
        return false;
    }
};

int countIn(Server_Player *player, const char *zoneName, const QString &name)
{
    int n = 0;
    for (const Server_Card *card : player->getZones().value(zoneName)->getCards()) {
        n += card->getName() == name ? 1 : 0;
    }
    return n;
}

TEST_F(ValuesInComparisonsTest, DestroyAllReadsANamedSVarAndUndoes)
{
    startGame();
    put(players[0], "Test Bear");
    put(players[0], "Test Bear"); // Foo = 2: the caster controls two creatures
    put(players[1], "Test Bear");
    put(players[1], "Test Ogre"); // mana value 4: survives
    Server_Card *spell = put(players[0], "Test Melt", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(countIn(players[0], ZoneNames::GRAVE, "Test Bear"), 2);
    EXPECT_EQ(countIn(players[1], ZoneNames::GRAVE, "Test Bear"), 1);
    EXPECT_EQ(countIn(players[1], ZoneNames::TABLE, "Test Ogre"), 1);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(countIn(players[0], ZoneNames::TABLE, "Test Bear"), 2);
    EXPECT_EQ(countIn(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(countIn(players[0], ZoneNames::GRAVE, "Test Bear"), 0);
}

// Bears are mana value 2, the Ogre 4; the caster controls two creatures, so the value read is 2.
TEST_F(ValuesInComparisonsTest, CmcLeYReadsSVarYAndUndoes)
{
    startGame();
    put(players[0], "Test Bear");
    put(players[0], "Test Bear");
    put(players[1], "Test Ogre");
    Server_Card *spell = put(players[0], "Test Yle", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(countIn(players[0], ZoneNames::GRAVE, "Test Bear"), 2);
    EXPECT_EQ(countIn(players[1], ZoneNames::TABLE, "Test Ogre"), 1);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(countIn(players[0], ZoneNames::TABLE, "Test Bear"), 2);
}

TEST_F(ValuesInComparisonsTest, CmcEqYAndCmcEqXDestroyOnlyAnExactMatch)
{
    for (const char *name : {"Test Yeq", "Test Xeq"}) {
        startGame();
        put(players[0], "Test Bear");
        put(players[0], "Test Bear");
        put(players[1], "Test Ogre");
        Server_Card *spell = put(players[0], name, ZoneNames::STACK);
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << name;
        EXPECT_EQ(countIn(players[0], ZoneNames::GRAVE, "Test Bear"), 2) << name;
        EXPECT_EQ(countIn(players[1], ZoneNames::TABLE, "Test Ogre"), 1) << name;
    }
}

TEST_F(ValuesInComparisonsTest, UndefinedYStaysManualAndChangesNothing)
{
    startGame();
    put(players[0], "Test Bear");
    Server_Card *spell = put(players[0], "Test Noy", ZoneNames::STACK);
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(countIn(players[0], ZoneNames::TABLE, "Test Bear"), 1);
}

TEST_F(ValuesInComparisonsTest, NamedSVarStaysManualWhenAutomationIsOff)
{
    startGame(false, false);
    put(players[0], "Test Bear");
    Server_Card *spell = put(players[0], "Test Melt", ZoneNames::STACK);
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(countIn(players[0], ZoneNames::TABLE, "Test Bear"), 1);
}

TEST_F(ValuesInComparisonsTest, HighestLifeWinnerIsTheOnlyPlayerNotOfferedTheConcede)
{
    startGame();
    GameEventStorage lifeEvents;
    players[0]->changeLife(-5, lifeEvents);
    players[2]->changeLife(-10, lifeEvents); // B (40) is alone at the top
    Server_Card *spell = put(players[0], "Test Champion", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    // WinsGame asks every other player to concede, in seat order: A first, then C. B (the winner) is never asked.
    const Event_PromptRequest first = requestOf(ges);
    ASSERT_TRUE(first.has_prompt());
    GameEventStorage second;
    ASSERT_EQ(answer(players[0], first.prompt().prompt_id(), {1}, second), Response::RespOk); // A declines
    const Event_PromptRequest next = requestOf(second);
    ASSERT_TRUE(next.has_prompt());
    GameEventStorage done;
    ASSERT_EQ(answer(players[2], next.prompt().prompt_id(), {1}, done), Response::RespOk); // C declines
    EXPECT_TRUE(hasGameEndNotice(done));
    for (auto *p : players) {
        EXPECT_FALSE(p->getConceded()); // the server never ends the game by itself
    }
    GameEventStorage undone;
    EXPECT_EQ(undoResolve(players[0], undone), Response::RespOk);
}

TEST_F(ValuesInComparisonsTest, TieGatedHighestLifeWinOffersTheConcedeOnlyWhenOnePlayerLeads)
{
    startGame();
    GameEventStorage lifeEvents;
    players[2]->changeLife(-10, lifeEvents); // A and B tie at the top: the gate fails and nothing is asked
    Server_Card *tied = put(players[0], "Test Tiegate", ZoneNames::STACK);
    GameEventStorage tiedEvents;
    ASSERT_EQ(resolve(players[0], tied, tiedEvents), Response::RespOk);
    EXPECT_FALSE(requestOf(tiedEvents).has_prompt());
    EXPECT_FALSE(hasGameEndNotice(tiedEvents));

    players[0]->changeLife(-5, lifeEvents); // B (40) now leads alone: A is asked first
    Server_Card *lead = put(players[0], "Test Tiegate", ZoneNames::STACK);
    GameEventStorage leadEvents;
    ASSERT_EQ(resolve(players[0], lead, leadEvents), Response::RespOk);
    const Event_PromptRequest first = requestOf(leadEvents);
    ASSERT_TRUE(first.has_prompt());
    for (auto *p : players) {
        EXPECT_FALSE(p->getConceded());
    }
    GameEventStorage undone;
    EXPECT_EQ(undoResolve(players[0], undone), Response::RespOk);
}

} // namespace
