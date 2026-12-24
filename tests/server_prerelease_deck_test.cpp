/** @file server_prerelease_deck_test.cpp
 *  @brief A prerelease deck must be built from the player's event pool (cockatrice-commander#722).
 *  @ingroup Tests
 */

#include "game/server_abstract_player.h"
#include "game/server_game.h"
#include "libcockatrice/protocol/pb/response.pb.h"
#include "libcockatrice/protocol/pb/server_message.pb.h"
#include "libcockatrice/server/dev/servatrice_in_memory_database_interface.h"
#include "server.h"
#include "server_prerelease_deck_validation.h"
#include "server_protocolhandler.h"
#include "server_response_containers.h"
#include "server_room.h"

#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/deck_list/tree/inner_deck_list_node.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_set_sideboard_lock.pb.h>
#include <libcockatrice/protocol/pb/command_set_sideboard_plan.pb.h>
#include <libcockatrice/protocol/pb/commands.pb.h>
#include <libcockatrice/protocol/pb/response_deck_validation.pb.h>
#include <libcockatrice/protocol/pb/room_commands.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/protocol/pb/session_commands.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <memory>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

PrereleasePoolCard poolCard(const char *name, int count = 1, const char *set = "fra")
{
    PrereleasePoolCard card;
    card.set_name(name);
    card.set_set(set);
    card.set_count(count);
    return card;
}

/** 23 spells, 2 to 3 copies each where the pool has them. */
QList<PrereleasePoolCard> samplePool()
{
    QList<PrereleasePoolCard> pool;
    for (int i = 0; i < 20; ++i) {
        pool << poolCard(qPrintable(QStringLiteral("Common %1").arg(i)));
    }
    pool << poolCard("Lightning Strike", 2) << poolCard("Fire // Ice") << poolCard("Snow-Covered Forest");
    return pool;
}

/** A legal 40: 23 pool cards and 17 basics from the event's set. */
DeckList legalDeck()
{
    DeckList deck;
    for (int i = 0; i < 20; ++i) {
        deck.addCard(QStringLiteral("Common %1").arg(i), DECK_ZONE_MAIN, -1, {"FRA"});
    }
    deck.addCards("Lightning Strike", 2, DECK_ZONE_MAIN, -1, {"FRA"});
    deck.addCard("Fire", DECK_ZONE_MAIN, -1, {"FRA"}); // the front face names a split card
    deck.addCards("Mountain", 9, DECK_ZONE_MAIN, -1, {"FRA", "275"});
    deck.addCards("Forest", 8, DECK_ZONE_MAIN, -1, {"FRA"});
    deck.addCards("Island", 30, DECK_ZONE_SIDE, -1, {"fra"}); // basics are unlimited
    return deck;
}

TEST(PrereleaseDeckCheck, ALegalDeckHasNoProblems)
{
    EXPECT_TRUE(Server_PrereleaseDeckValidation::problems(legalDeck(), samplePool()).isEmpty());
}

TEST(PrereleaseDeckCheck, AnExtraCopyIsNamed)
{
    DeckList deck = legalDeck();
    deck.addCard("Lightning Strike", DECK_ZONE_SIDE, -1, {"FRA"}); // main + side together
    const QStringList found = Server_PrereleaseDeckValidation::problems(deck, samplePool());
    ASSERT_EQ(found.size(), 1);
    EXPECT_TRUE(found.first().contains("Lightning Strike: 3 copies")) << found.first().toStdString();
}

TEST(PrereleaseDeckCheck, ACardFromOutsideThePoolIsNamed)
{
    DeckList deck = legalDeck();
    deck.addCard("Sol Ring", DECK_ZONE_SIDE);
    deck.addCard("Snow-Covered Forest", DECK_ZONE_MAIN, -1, {"FRA"}); // in the pool: fine
    const QStringList found = Server_PrereleaseDeckValidation::problems(deck, samplePool());
    ASSERT_EQ(found.size(), 1);
    EXPECT_EQ(found.first(), "Sol Ring isn't in your pool.");
}

TEST(PrereleaseDeckCheck, AnOffSetBasicIsRefused)
{
    DeckList deck = legalDeck();
    deck.addCard("Plains", DECK_ZONE_MAIN, -1, {"UNH"});
    deck.addCard("Swamp", DECK_ZONE_MAIN);
    const QStringList found = Server_PrereleaseDeckValidation::problems(deck, samplePool());
    ASSERT_EQ(found.size(), 2);
    EXPECT_TRUE(found.contains("Basic land Plains (UNH) isn't from this event's set."));
    EXPECT_TRUE(found.contains("Basic land Swamp (no set) isn't from this event's set."));
}

TEST(PrereleaseDeckCheck, ADeckAsAPoolMergesPrintingsAndPassesItself)
{
    DeckList deck = legalDeck();
    deck.addCards("Lightning Strike", 1, DECK_ZONE_SIDE, -1, {"FRA"});
    const QList<PrereleasePoolCard> pool = Server_PrereleaseDeckValidation::poolFromDeck(deck);
    int strikes = 0, entries = 0;
    for (const PrereleasePoolCard &card : pool) {
        if (card.name() == "Lightning Strike") {
            strikes += static_cast<int>(card.count());
            ++entries;
        }
    }
    EXPECT_EQ(strikes, 3);
    EXPECT_EQ(entries, 1);
    EXPECT_TRUE(Server_PrereleaseDeckValidation::problems(deck, pool).isEmpty());
}

TEST(PrereleaseDeckCheck, UnderFortyIsRefused)
{
    DeckList deck;
    deck.addCards("Lightning Strike", 2, DECK_ZONE_MAIN, -1, {"FRA"});
    deck.addCards("Mountain", 37, DECK_ZONE_MAIN, -1, {"FRA"});
    const QStringList found = Server_PrereleaseDeckValidation::problems(deck, samplePool());
    ASSERT_EQ(found.size(), 1);
    EXPECT_TRUE(found.first().startsWith("The main deck has 39 cards"));
}

// --- sealed Commander

/** 100 cards: a commander, Sol Ring and 98 fillers. */
QList<PrereleasePoolCard> commanderPool()
{
    QList<PrereleasePoolCard> pool;
    pool << poolCard("Zur the Enchanter") << poolCard("Sol Ring");
    for (int i = 0; i < 98; ++i) {
        pool << poolCard(qPrintable(QStringLiteral("Filler %1").arg(i)));
    }
    return pool;
}

/** 100 main-deck cards: the commander (marked), Sol Ring and @p fillers. */
DeckList commanderDeck(bool markCommander = true, int fillers = 98)
{
    DeckList deck;
    deck.addCard("Zur the Enchanter", DECK_ZONE_MAIN, -1, {"FRA"})->setCommander(markCommander);
    deck.addCard("Sol Ring", DECK_ZONE_MAIN, -1, {"FRA"});
    for (int i = 0; i < fillers; ++i) {
        deck.addCard(QStringLiteral("Filler %1").arg(i), DECK_ZONE_MAIN, -1, {"FRA"});
    }
    return deck;
}

TEST(PrereleaseDeckCheck, ACommanderDeckIsExactlyOneHundredWithOneCommander)
{
    EXPECT_TRUE(Server_PrereleaseDeckValidation::problems(commanderDeck(), commanderPool(), true).isEmpty());
    // The 40-card checks accept it too: they only impose a minimum.
    EXPECT_TRUE(Server_PrereleaseDeckValidation::problems(commanderDeck(), commanderPool()).isEmpty());
}

TEST(PrereleaseDeckCheck, ACommanderDeckWithoutAMarkedCommanderIsRefused)
{
    const QStringList found = Server_PrereleaseDeckValidation::problems(commanderDeck(false), commanderPool(), true);
    ASSERT_EQ(found.size(), 1);
    EXPECT_EQ(found.first(), "Exactly one card must be marked as the commander; 0 are.");
}

TEST(PrereleaseDeckCheck, ACommanderDeckThatIsNotOneHundredIsRefused)
{
    const QStringList found = Server_PrereleaseDeckValidation::problems(commanderDeck(true, 97), commanderPool(), true);
    ASSERT_EQ(found.size(), 1);
    EXPECT_TRUE(found.first().startsWith("The main deck has 99 cards")) << found.first().toStdString();
}

TEST(PrereleaseDeckCheck, ACommanderDeckIsSingleton)
{
    QList<PrereleasePoolCard> pool = commanderPool();
    pool[1].set_count(2);                    // two Sol Rings were opened
    DeckList deck = commanderDeck(true, 97); // 99 cards, room for one more
    deck.addCard("Sol Ring", DECK_ZONE_MAIN, -1, {"FRA"});
    const QStringList found = Server_PrereleaseDeckValidation::problems(deck, pool, true);
    ASSERT_EQ(found.size(), 1);
    EXPECT_TRUE(found.first().contains("Sol Ring: 2 copies")) << found.first().toStdString();
}

TEST(PrereleaseDeckCheck, ACommanderNotInThePoolIsNamed)
{
    QList<PrereleasePoolCard> pool = commanderPool();
    pool.removeFirst(); // no Zur
    const QStringList found = Server_PrereleaseDeckValidation::problems(commanderDeck(), pool, true);
    ASSERT_EQ(found.size(), 1);
    EXPECT_EQ(found.first(), "Zur the Enchanter isn't in your pool.");
}

TEST(PrereleaseDeckCheck, ABasicLandCantBeTheCommander)
{
    DeckList deck = commanderDeck(false, 97);
    deck.addCard("Plains", DECK_ZONE_MAIN, -1, {"FRA"})->setCommander(true); // 100 cards, one (basic) commander
    const QStringList found = Server_PrereleaseDeckValidation::problems(deck, commanderPool(), true);
    ASSERT_EQ(found.size(), 1);
    EXPECT_EQ(found.first(), "A basic land can't be your commander.");
}

TEST(PrereleaseDeckCheck, ARulesOverrideAllowsADraftDeckWithDuplicates)
{
    DeckList deck;
    deck.addCard("Zur the Enchanter", DECK_ZONE_MAIN, -1, {"FRA"})->setCommander(true);
    deck.addCards("Sol Ring", 2, DECK_ZONE_MAIN, -1, {"FRA"});
    deck.addCards("Plains", 57, DECK_ZONE_MAIN, -1, {"FRA"}); // 60 cards
    QList<PrereleasePoolCard> pool;
    pool << poolCard("Zur the Enchanter") << poolCard("Sol Ring", 2);

    const auto draft =
        Server_PrereleaseDeckValidation::DeckRules{.commander = true, .singleton = false, .deckSize = 60};
    EXPECT_TRUE(Server_PrereleaseDeckValidation::problems(deck, pool, draft).isEmpty());
    // The default Commander rules refuse it: not 100 cards, and Sol Ring is not singleton.
    EXPECT_EQ(Server_PrereleaseDeckValidation::problems(deck, pool, true).size(), 2);
}

TEST(PrereleaseDeckCheck, CommanderLimitedAllowsSixtyPlus)
{
    QList<PrereleasePoolCard> pool;
    pool << poolCard("Zur the Enchanter") << poolCard("Sol Ring", 3);
    DeckList deck;
    deck.addCard("Zur the Enchanter", DECK_ZONE_MAIN, -1, {"FRA"})->setCommander(true);
    deck.addCards("Sol Ring", 2, DECK_ZONE_MAIN, -1, {"FRA"});
    deck.addCards("Plains", 58, DECK_ZONE_MAIN, -1, {"FRA"}); // 61 cards
    const auto limited = Server_PrereleaseDeckValidation::DeckRules{
        .commander = true, .singleton = false, .deckSize = 60, .atLeast = true};
    EXPECT_TRUE(Server_PrereleaseDeckValidation::problems(deck, pool, limited).isEmpty());

    DeckList shortDeck;
    shortDeck.addCard("Zur the Enchanter", DECK_ZONE_MAIN, -1, {"FRA"})->setCommander(true);
    shortDeck.addCards("Plains", 58, DECK_ZONE_MAIN, -1, {"FRA"}); // 59 cards
    const QStringList found = Server_PrereleaseDeckValidation::problems(shortDeck, pool, limited);
    ASSERT_EQ(found.size(), 1);
    EXPECT_TRUE(found.first().startsWith("The main deck has 59 cards")) << found.first().toStdString();

    // Exactly 60 when atLeast is off.
    const auto exact =
        Server_PrereleaseDeckValidation::DeckRules{.commander = true, .singleton = false, .deckSize = 60};
    EXPECT_EQ(Server_PrereleaseDeckValidation::problems(deck, pool, exact).size(), 1);
}

TEST(PrereleaseDeckCheck, ALimitedPartnerPairNeedsTheRule)
{
    QList<PrereleasePoolCard> pool;
    pool << poolCard("Legend A") << poolCard("Legend B");
    DeckList deck;
    deck.addCard("Legend A", DECK_ZONE_MAIN, -1, {"FRA"})->setCommander(true);
    deck.addCard("Legend B", DECK_ZONE_MAIN, -1, {"FRA"})->setCommander(true);
    deck.addCards("Plains", 98, DECK_ZONE_MAIN, -1, {"FRA"}); // 100 cards
    const auto one = Server_PrereleaseDeckValidation::DeckRules{.commander = true};
    const auto two = Server_PrereleaseDeckValidation::DeckRules{.commander = true, .maxCommanders = 2};
    const QStringList refused = Server_PrereleaseDeckValidation::problems(deck, pool, one);
    ASSERT_EQ(refused.size(), 1);
    EXPECT_TRUE(refused.first().contains("Exactly one card")) << refused.first().toStdString();
    EXPECT_TRUE(Server_PrereleaseDeckValidation::problems(deck, pool, two).isEmpty());
}

TEST(PrereleaseDeckCheck, APresetBuildsTheCommanderRules)
{
    CommanderLimitedConfig box;
    box.deckSize = 60;
    box.singleton = false;
    box.deckSizeIsMinimum = true;
    box.maxCommanders = 2;
    box.ignoreColorIdentity = true;
    const auto rules = Server_PrereleaseDeckValidation::fromConfig(true, box);
    EXPECT_EQ(rules.deckSize, 60);
    EXPECT_FALSE(rules.singleton);
    EXPECT_TRUE(rules.atLeast);
    EXPECT_EQ(rules.maxCommanders, 2);

    // A 61-card deck with duplicates is legal under the Box League rules, and refused under the sealed 100 ones.
    DeckList deck;
    deck.addCard("Zur the Enchanter", DECK_ZONE_MAIN, -1, {"FRA"})->setCommander(true);
    deck.addCards("Sol Ring", 2, DECK_ZONE_MAIN, -1, {"FRA"});
    deck.addCards("Plains", 58, DECK_ZONE_MAIN, -1, {"FRA"});
    QList<PrereleasePoolCard> pool;
    pool << poolCard("Zur the Enchanter") << poolCard("Sol Ring", 2);
    EXPECT_TRUE(Server_PrereleaseDeckValidation::problems(deck, pool, rules).isEmpty());
    EXPECT_FALSE(Server_PrereleaseDeckValidation::problems(deck, pool, true).isEmpty());
}

// --- through Command_DeckSelect in a real lobby

class FakeServer : public Server
{
public:
    explicit FakeServer(Server_DatabaseInterface *db)
    {
        setDatabaseInterface(db);
    }
    void insertRoom(Server_Room *newRoom)
    {
        addRoom(newRoom);
    }
};

class DeckHandler : public Server_ProtocolHandler
{
public:
    DeckHandler(Server *_server, Server_DatabaseInterface *_db) : Server_ProtocolHandler(_server, _db)
    {
    }
    QString getAddress() const override
    {
        return {};
    }
    QString getConnectionType() const override
    {
        return {};
    }
    Response::ResponseCode lastResponseCode = Response::RespNothing;

protected:
    void transmitProtocolItem(const ServerMessage &item) override
    {
        if (item.message_type() == ServerMessage::RESPONSE) {
            lastResponseCode = item.response().response_code();
        }
    }
};

class PrereleaseDeckSelectTest : public ::testing::Test
{
protected:
    Servatrice_InMemoryDatabaseInterface db;
    FakeServer server{&db};
    Server_Room *room = nullptr;
    std::unique_ptr<DeckHandler> host;
    int lobby = -1;

    void SetUp() override
    {
        ServerInfo_User user;
        user.set_name("host");
        user.set_user_level(ServerInfo_User::IsUser | ServerInfo_User::IsRegistered);
        user.set_id(1);
        db.addUser(user);
        db.setAuthenticationResult(PasswordRight);
        room = new Server_Room(1, 1000, "test room", "", "", "", false, "Welcome", QStringList(), &server);
        server.insertRoom(room);
        host = std::make_unique<DeckHandler>(&server, &db);

        int cmdId = 1;
        CommandContainer login;
        login.set_cmd_id(cmdId++);
        Command_Login loginCmd;
        loginCmd.set_user_name("host");
        login.add_session_command()->MutableExtension(Command_Login::ext)->CopyFrom(loginCmd);
        host->processCommandContainer(login);
        CommandContainer joinRoom;
        joinRoom.set_cmd_id(cmdId++);
        Command_JoinRoom jr;
        jr.set_room_id(1);
        joinRoom.add_session_command()->MutableExtension(Command_JoinRoom::ext)->CopyFrom(jr);
        host->processCommandContainer(joinRoom);
        CommandContainer create;
        create.set_cmd_id(cmdId++);
        create.set_room_id(1);
        Command_CreateGame cmd;
        cmd.set_prerelease_event(true);
        create.add_room_command()->MutableExtension(Command_CreateGame::ext)->CopyFrom(cmd);
        host->processCommandContainer(create);
        ASSERT_EQ(host->lastResponseCode, Response::RespOk);
        lobby = room->getGames().lastKey();
    }

    void TearDown() override
    {
        delete room;
        room = nullptr;
    }

    Server_AbstractPlayer *me() const
    {
        return room->getGames().value(lobby)->getPlayers().first();
    }

    Response::ResponseCode selectDeck(const DeckList &deck, ResponseContainer &rc)
    {
        GameCommand command;
        command.MutableExtension(Command_DeckSelect::ext)->set_deck(deck.writeToString_Native().toStdString());
        GameEventStorage ges;
        return me()->processGameCommand(command, rc, ges);
    }
};

TEST_F(PrereleaseDeckSelectTest, ADeckBuiltOutsideTheEventBecomesThePoolAndIsLocked)
{
    ResponseContainer rc(1);
    EXPECT_EQ(selectDeck(legalDeck(), rc), Response::RespOk);
    QList<PrereleasePoolCard> pool;
    ASSERT_EQ(server.getPrereleasePools().fetch(lobby, "host", "host", pool), Server_PrereleasePools::Status::Ok);
    int copies = 0;
    for (const PrereleasePoolCard &card : pool) {
        copies += static_cast<int>(card.count());
    }
    EXPECT_EQ(copies, 70); // main deck and sideboard

    // Locked: a later pick must come from that pool, and the pool can't be submitted again.
    DeckList cheat = legalDeck();
    cheat.addCard("Sol Ring", DECK_ZONE_MAIN);
    ResponseContainer refused(2);
    EXPECT_EQ(selectDeck(cheat, refused), Response::RespContextError);
    const auto *why = dynamic_cast<Response_DeckValidation *>(refused.getResponseExtension());
    ASSERT_NE(why, nullptr);
    EXPECT_EQ(why->problems(0), "Sol Ring isn't in your pool.");
    EXPECT_EQ(server.getPrereleasePools().submit(lobby, "host", samplePool()),
              Server_PrereleasePools::Status::AlreadySubmitted);
}

TEST_F(PrereleaseDeckSelectTest, AnOutsideDeckUnderFortyIsRefusedAndSubmitsNothing)
{
    DeckList small;
    small.addCards("Common 1", 30, DECK_ZONE_MAIN, -1, {"FRA"});
    ResponseContainer rc(1);
    EXPECT_EQ(selectDeck(small, rc), Response::RespContextError);
    const auto *why = dynamic_cast<Response_DeckValidation *>(rc.getResponseExtension());
    ASSERT_NE(why, nullptr);
    ASSERT_EQ(why->problems_size(), 1);
    EXPECT_NE(why->problems(0).find("at least 40"), std::string::npos);
    QList<PrereleasePoolCard> pool;
    EXPECT_EQ(server.getPrereleasePools().fetch(lobby, "host", "host", pool), Server_PrereleasePools::Status::NoPool);
}

TEST_F(PrereleaseDeckSelectTest, AnAdoptedDecksSetLessBasicsStayLegal)
{
    DeckList deck;
    deck.addCards("Common 1", 20, DECK_ZONE_MAIN, -1, {"FRA"});
    deck.addCards("Plains", 20, DECK_ZONE_MAIN); // no printing, as decks built elsewhere often have
    ResponseContainer first(1);
    ASSERT_EQ(selectDeck(deck, first), Response::RespOk);
    ResponseContainer again(2);
    EXPECT_EQ(selectDeck(deck, again), Response::RespOk);
}

TEST_F(PrereleaseDeckSelectTest, ThePoolDecidesAndTheReasonsComeBack)
{
    ASSERT_EQ(server.getPrereleasePools().submit(lobby, "host", samplePool()), Server_PrereleasePools::Status::Ok);
    DeckList cheat = legalDeck();
    cheat.addCard("Sol Ring", DECK_ZONE_MAIN);
    ResponseContainer refused(1);
    EXPECT_EQ(selectDeck(cheat, refused), Response::RespContextError);
    const auto *why = dynamic_cast<Response_DeckValidation *>(refused.getResponseExtension());
    ASSERT_NE(why, nullptr);
    EXPECT_EQ(why->problems(0), "Sol Ring isn't in your pool.");

    ResponseContainer accepted(2);
    EXPECT_EQ(selectDeck(legalDeck(), accepted), Response::RespOk);
}

TEST_F(PrereleaseDeckSelectTest, SideboardingCantDropTheMainDeckUnderForty)
{
    ASSERT_EQ(server.getPrereleasePools().submit(lobby, "host", samplePool()), Server_PrereleasePools::Status::Ok);
    ResponseContainer rc(1);
    ASSERT_EQ(selectDeck(legalDeck(), rc), Response::RespOk);
    GameCommand unlock;
    unlock.MutableExtension(Command_SetSideboardLock::ext)->set_locked(false);
    GameEventStorage unlockGes;
    ASSERT_EQ(me()->processGameCommand(unlock, rc, unlockGes), Response::RespOk);

    GameCommand swap; // one out, one in: still 40
    auto *plan = swap.MutableExtension(Command_SetSideboardPlan::ext);
    auto *out = plan->add_move_list();
    out->set_card_name("Mountain");
    out->set_start_zone(DECK_ZONE_MAIN);
    out->set_target_zone(DECK_ZONE_SIDE);
    auto *in = plan->add_move_list();
    in->set_card_name("Island");
    in->set_start_zone(DECK_ZONE_SIDE);
    in->set_target_zone(DECK_ZONE_MAIN);
    GameEventStorage ges;
    EXPECT_EQ(me()->processGameCommand(swap, rc, ges), Response::RespOk);

    GameCommand shrink; // one out only: 39
    auto *cut = shrink.MutableExtension(Command_SetSideboardPlan::ext)->add_move_list();
    cut->set_card_name("Mountain");
    cut->set_start_zone(DECK_ZONE_MAIN);
    cut->set_target_zone(DECK_ZONE_SIDE);
    EXPECT_EQ(me()->processGameCommand(shrink, rc, ges), Response::RespContextError);
}

} // namespace
