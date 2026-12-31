/** @file commander_rules_test.cpp
 *  @brief Tests for the opt-in Commander bookkeeping: command zone, commander tax and commander damage.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "movecard_test_fixture.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <climits>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_counter.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_del_counter.pb.h>
#include <libcockatrice/protocol/pb/command_inc_counter.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_designation.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_move_card.pb.h>
#include <libcockatrice/protocol/pb/event_player_properties_changed.pb.h>
#include <libcockatrice/protocol/pb/event_roll_die.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/room_event.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/protocol/pb/session_event.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/card_ref.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

namespace
{

// Deterministic RNG: shuffles and the first-player pick always take the lowest value.
using movecard_test::LowestRng;

// Returns queued values for d20 rolls (the first-player roll-off), the lowest value for everything else.
class D20Rng : public RNG_Abstract
{
public:
    QList<int> d20;
    unsigned int rand(int min, int max) override
    {
        if (min == 1 && max == 20 && !d20.isEmpty()) {
            return static_cast<unsigned int>(d20.takeFirst());
        }
        return static_cast<unsigned int>(min);
    }
};

class FakeUserInterface : public Server_AbstractUserInterface
{
public:
    FakeUserInterface(Server *_server, const ServerInfo_User &_userInfo) : Server_AbstractUserInterface(_server)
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
    void sendProtocolItem(const GameEventContainer &container) override
    {
        for (const GameEvent &event : container.event_list()) {
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                notices.append(event.GetExtension(Event_GameLogNotice::ext).notice_type());
            }
            if (event.HasExtension(Event_RollDie::ext)) {
                rolls.append({event.player_id(), static_cast<int>(event.GetExtension(Event_RollDie::ext).value())});
            }
            if (event.HasExtension(Event_PlayerPropertiesChanged::ext)) {
                const auto &props = event.GetExtension(Event_PlayerPropertiesChanged::ext).player_properties();
                if (props.has_monarch()) {
                    monarchChanges.append({event.player_id(), props.monarch()});
                }
            }
        }
    }
    QList<int> notices;           // log notices this client was sent, in order
    QList<QPair<int, int>> rolls; // (player id, value) of each die roll this client was sent
    QList<QPair<int, bool>> monarchChanges;
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

/// A server that can carry a card script library, as Servatrice has when game/forge_cardsfolder is set.
class ScriptedServer : public FakeServer
{
public:
    rules::CardScriptLibrary library;
    bool hasLibrary = false;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return hasLibrary ? &library : nullptr;
    }
};

const QString COMMANDER_A = "Atraxa, Praetors' Voice";
const QString COMMANDER_B = "Kenrith, the Returned King";
const QString COMMANDER_C = "Edgar Markov";

std::string makeDeck(const QString &commander)
{
    DeckList deck;
    deck.setBannerCard(CardRef{commander});
    deck.addCard(commander, "main");
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

QList<Event_GameLogNotice> noticesOf(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
{
    QList<Event_GameLogNotice> result;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext) &&
            event.GetExtension(Event_GameLogNotice::ext).notice_type() == type) {
            result.append(event.GetExtension(Event_GameLogNotice::ext));
        }
    }
    return result;
}

int countLethalNotices(const GameEventStorage &ges)
{
    return static_cast<int>(noticesOf(ges, Event_GameLogNotice::COMMANDER_DAMAGE_LETHAL).size());
}

class CommanderRulesTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User userA;
    ServerInfo_User userB;
    ServerInfo_User userC;
    FakeUserInterface *uiA = nullptr;
    FakeUserInterface *uiB = nullptr;
    FakeUserInterface *uiC = nullptr;
    Server_Game *game = nullptr;
    Server_Player *playerA = nullptr;
    Server_Player *playerB = nullptr;
    Server_Player *playerC = nullptr; // only in three-player games

    void SetUp() override
    {
        rng = &testRng;
        userA.set_name("A");
        userA.set_user_level(ServerInfo_User::IsRegistered);
        userB.set_name("B");
        userB.set_user_level(ServerInfo_User::IsRegistered);
        uiA = new FakeUserInterface(&server, userA);
        uiB = new FakeUserInterface(&server, userB);
        userC.set_name("C");
        userC.set_user_level(ServerInfo_User::IsRegistered);
        uiC = new FakeUserInterface(&server, userC);
    }

    void TearDown() override
    {
        delete game;
        delete uiA;
        delete uiB;
        delete uiC;
        rng = nullptr;
    }

    void startGame(bool commanderRules, int playerCount = 2)
    {
        GameConfig config{.creatorInfo = userA,
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = playerCount,
                          .gameTypes = QList<int>(),
                          .onlyBuddies = false,
                          .onlyRegistered = false,
                          .spectatorsAllowed = false,
                          .spectatorsNeedPassword = false,
                          .spectatorsCanTalk = false,
                          .spectatorsSeeEverything = false,
                          .startingLifeTotal = commanderRules ? 40 : 20,
                          .shareDecklistsOnLoad = false,
                          .shufflePlayers = false,
                          .commanderRules = commanderRules};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
        game->addPlayer(uiA, rc, GameRoleInfo{}, false);
        game->addPlayer(uiB, rc, GameRoleInfo{}, false);
        if (playerCount > 2) {
            game->addPlayer(uiC, rc, GameRoleInfo{}, false);
        }

        const auto players = game->getPlayers();
        playerA = qobject_cast<Server_Player *>(players.value(0));
        playerB = qobject_cast<Server_Player *>(players.value(1));
        ASSERT_NE(playerA, nullptr);
        ASSERT_NE(playerB, nullptr);
        if (playerCount > 2) {
            playerC = qobject_cast<Server_Player *>(players.value(2));
            ASSERT_NE(playerC, nullptr);
            selectDeck(playerC, COMMANDER_C);
            playerC->setReadyStart(true);
        }

        if (playerADeck.empty()) {
            selectDeck(playerA, COMMANDER_A);
        } else {
            selectDeckString(playerA, playerADeck);
        }
        selectDeck(playerB, COMMANDER_B);
        playerA->setReadyStart(true);
        playerB->setReadyStart(true);
        // doStartGameIfReady is a private slot reached through a queued signal; call it directly.
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        ASSERT_TRUE(game->getGameStarted());
        keepAllOpeningHands(game);
    }

    static void selectDeckString(Server_Player *player, const std::string &deckString)
    {
        Command_DeckSelect cmd;
        cmd.set_deck(deckString);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(player->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
    }

    std::string playerADeck; // when set, player A uses this instead of the banner-only deck

    static void selectDeck(Server_Player *player, const QString &commander)
    {
        Command_DeckSelect cmd;
        cmd.set_deck(makeDeck(commander));
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(player->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static int counterValue(Server_Player *player, int counterId)
    {
        const Server_Counter *counter = player->getCounters().value(counterId, nullptr);
        return counter ? counter->getCount() : INT_MIN;
    }

    static int life(Server_Player *player)
    {
        return counterValue(player, Server_Player::LIFE_COUNTER_ID);
    }

    static Server_Card *commanderOf(Server_Player *player)
    {
        const auto commanders = player->getCommanders();
        return commanders.isEmpty() ? nullptr : const_cast<Server_Card *>(commanders.first());
    }

    static void move(Server_Player *player, Server_Card *card, const char *from, const char *to, GameEventStorage &ges)
    {
        CardToMove cardToMove;
        cardToMove.set_card_id(card->getId());
        const QList<const CardToMove *> cards = {&cardToMove};
        ASSERT_EQ(player->moveCard(ges, zone(player, from), cards, zone(player, to), 0, 0, false, false, false),
                  Response::RespOk);
    }

    /// A client's explicit cast of @p card from @p from onto @p player's stack (raises commander tax from command).
    static void cast(Server_Player *player, Server_Card *card, const char *from, GameEventStorage &ges)
    {
        Command_MoveCard cmd;
        cmd.set_start_player_id(player->getPlayerId());
        cmd.set_start_zone(from);
        cmd.set_target_player_id(player->getPlayerId());
        cmd.set_target_zone(ZoneNames::STACK);
        cmd.set_x(-1);
        cmd.set_y(0);
        cmd.set_intent(Command_MoveCard::INTENT_CAST);
        cmd.mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        ResponseContainer rc(0);
        ASSERT_EQ(player->cmdMoveCard(cmd, rc, ges), Response::RespOk);
    }

    static int handSize(Server_Player *player)
    {
        return static_cast<int>(zone(player, ZoneNames::HAND)->getCards().size());
    }

    static Response::ResponseCode setDesignation(Server_Player *player, int designation, int target)
    {
        Command_SetDesignation cmd;
        cmd.set_designation(static_cast<Command_SetDesignation::Designation>(designation));
        cmd.set_player_id(target);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdSetDesignation(cmd, rc, ges);
    }

    Server_Player *activePlayer() const
    {
        return qobject_cast<Server_Player *>(game->getPlayers().value(game->getActivePlayer()));
    }

    static Response::ResponseCode incCounter(Server_Player *player, int counterId, int delta, GameEventStorage &ges)
    {
        Command_IncCounter cmd;
        cmd.set_counter_id(counterId);
        cmd.set_delta(delta);
        ResponseContainer rc(0);
        return player->cmdIncCounter(cmd, rc, ges);
    }
};

TEST_F(CommanderRulesTest, CommanderStartsInCommandZoneAt40Life)
{
    startGame(true);

    for (auto [player, name] : {std::pair{playerA, COMMANDER_A}, std::pair{playerB, COMMANDER_B}}) {
        Server_CardZone *command = zone(player, ZoneNames::COMMAND);
        ASSERT_NE(command, nullptr);
        ASSERT_EQ(command->getCards().size(), 1);
        Server_Card *commander = command->getCards().first();
        EXPECT_EQ(commander->getName(), name);
        EXPECT_TRUE(commander->isCommander());
        EXPECT_EQ(life(player), 40);

        const int taxId = player->getCommanderTaxCounterId(commander);
        ASSERT_NE(taxId, -1);
        EXPECT_EQ(counterValue(player, taxId), 0);

        // The commander left the library; the rest of the deck stayed.
        for (const Server_Card *card : zone(player, ZoneNames::DECK)->getCards()) {
            EXPECT_NE(card->getName(), name);
        }
    }

    // Each player tracks damage from the opposing commander, not their own.
    EXPECT_NE(playerB->getCommanderDamageCounterId(commanderOf(playerA)), -1);
    EXPECT_NE(playerA->getCommanderDamageCounterId(commanderOf(playerB)), -1);
    EXPECT_EQ(playerA->getCommanderDamageCounterId(commanderOf(playerA)), -1);
}

TEST_F(CommanderRulesTest, TaxGoesUpByTwoPerCastFromCommandZone)
{
    startGame(true);
    Server_Card *commander = commanderOf(playerA);
    ASSERT_NE(commander, nullptr);
    const int taxId = playerA->getCommanderTaxCounterId(commander);
    const int counterCount = playerA->getCounters().size();
    GameEventStorage ges;

    cast(playerA, commander, ZoneNames::COMMAND, ges);
    EXPECT_EQ(counterValue(playerA, taxId), 2);

    // Returning to the command zone from anywhere keeps the same commander and tax.
    move(playerA, commander, ZoneNames::STACK, ZoneNames::GRAVE, ges);
    move(playerA, commander, ZoneNames::GRAVE, ZoneNames::COMMAND, ges);
    EXPECT_EQ(counterValue(playerA, taxId), 2);
    EXPECT_EQ(playerA->getCounters().size(), counterCount);

    // A plain move from the command zone onto the battlefield is not a cast: it adds no tax.
    move(playerA, commander, ZoneNames::COMMAND, ZoneNames::TABLE, ges);
    EXPECT_EQ(counterValue(playerA, taxId), 2);

    // Moves that do not start a cast leave the command zone for free.
    move(playerA, commander, ZoneNames::TABLE, ZoneNames::EXILE, ges);
    move(playerA, commander, ZoneNames::EXILE, ZoneNames::COMMAND, ges);
    move(playerA, commander, ZoneNames::COMMAND, ZoneNames::HAND, ges);
    move(playerA, commander, ZoneNames::HAND, ZoneNames::COMMAND, ges);
    EXPECT_EQ(counterValue(playerA, taxId), 2);

    // Only another explicit cast from the command zone raises it again.
    cast(playerA, commander, ZoneNames::COMMAND, ges);
    EXPECT_EQ(counterValue(playerA, taxId), 4);
}

TEST_F(CommanderRulesTest, CommanderDamageLowersLifeAndFlagsLethalOnce)
{
    startGame(true);
    const int damageId = playerB->getCommanderDamageCounterId(commanderOf(playerA));
    ASSERT_NE(damageId, -1);

    GameEventStorage ges;
    ASSERT_EQ(incCounter(playerB, damageId, 20, ges), Response::RespOk);
    EXPECT_EQ(life(playerB), 20);
    EXPECT_EQ(countLethalNotices(ges), 0);

    ASSERT_EQ(incCounter(playerB, damageId, 1, ges), Response::RespOk);
    EXPECT_EQ(life(playerB), 19);
    EXPECT_EQ(countLethalNotices(ges), 1);

    // Already past 21: no second notice.
    ASSERT_EQ(incCounter(playerB, damageId, 3, ges), Response::RespOk);
    EXPECT_EQ(life(playerB), 16);
    EXPECT_EQ(countLethalNotices(ges), 1);

    // Correcting the tally down gives the life back.
    Command_SetCounter set;
    set.set_counter_id(damageId);
    set.set_value(5);
    ResponseContainer rc(0);
    ges.setForcedByJudge(playerB->getPlayerId());
    ASSERT_EQ(playerB->cmdSetCounter(set, rc, ges), Response::RespOk);
    EXPECT_EQ(life(playerB), 35);
}

TEST_F(CommanderRulesTest, FlaggedPartnersBothStartInCommandZone)
{
    DeckList deck;
    deck.setBannerCard(CardRef{COMMANDER_A});
    deck.addCard(COMMANDER_A, "main")->setCommander(true);
    deck.addCard(COMMANDER_C, "main")->setCommander(true);
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    playerADeck = deck.writeToString_Native().toStdString();
    startGame(true);

    Server_CardZone *command = zone(playerA, ZoneNames::COMMAND);
    ASSERT_NE(command, nullptr);
    ASSERT_EQ(command->getCards().size(), 2);
    EXPECT_EQ(playerA->getCommanders().size(), 2);
    for (const Server_Card *card : command->getCards()) {
        EXPECT_TRUE(card->isCommander());
    }
    EXPECT_EQ(zone(playerA, ZoneNames::DECK)->getCards().size(), 10);
}

TEST_F(CommanderRulesTest, CommanderNamesInCommentsTrailerSeedWhenNoCardIsFlagged)
{
    DeckList deck;
    deck.addCard(COMMANDER_A, "main");
    deck.addCard(COMMANDER_C, "main");
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    deck.setComments(
        QString("Notes\n\n[webatrice] {\"v\":1,\"commanders\":[\"%1\",\"%2\"]}").arg(COMMANDER_A, COMMANDER_C));
    playerADeck = deck.writeToString_Native().toStdString();
    startGame(true);

    EXPECT_EQ(zone(playerA, ZoneNames::COMMAND)->getCards().size(), 2);
    EXPECT_EQ(playerA->getCommanders().size(), 2);
}

TEST_F(CommanderRulesTest, UnflaggedDeckStillFallsBackToBannerCard)
{
    startGame(true);
    ASSERT_EQ(zone(playerA, ZoneNames::COMMAND)->getCards().size(), 1);
    EXPECT_EQ(zone(playerA, ZoneNames::COMMAND)->getCards().first()->getName(), COMMANDER_A);
}

// Cockatrice decks conventionally keep the commander in the sideboard, unmarked (#141).
std::string sideboardDeck(const QStringList &sideboard)
{
    DeckList deck;
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    for (const QString &name : sideboard) {
        deck.addCard(name, "side");
    }
    return deck.writeToString_Native().toStdString();
}

TEST_F(CommanderRulesTest, LoneSideboardCardStartsInCommandZone)
{
    playerADeck = sideboardDeck({COMMANDER_A, COMMANDER_A});
    startGame(true);

    Server_CardZone *command = zone(playerA, ZoneNames::COMMAND);
    ASSERT_EQ(command->getCards().size(), 1);
    EXPECT_EQ(command->getCards().first()->getName(), COMMANDER_A);
    EXPECT_TRUE(command->getCards().first()->isCommander());
    EXPECT_EQ(zone(playerA, ZoneNames::SIDEBOARD)->getCards().size(), 1); // the second copy stays
    EXPECT_EQ(zone(playerA, ZoneNames::DECK)->getCards().size(), 10);
}

TEST_F(CommanderRulesTest, BannerCardInSideboardStartsInCommandZone)
{
    DeckList deck;
    deck.setBannerCard(CardRef{COMMANDER_C});
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    deck.addCard(COMMANDER_C, "side");
    deck.addCard("Island", "side");
    playerADeck = deck.writeToString_Native().toStdString();
    startGame(true);

    ASSERT_EQ(zone(playerA, ZoneNames::COMMAND)->getCards().size(), 1);
    EXPECT_EQ(zone(playerA, ZoneNames::COMMAND)->getCards().first()->getName(), COMMANDER_C);
}

TEST_F(CommanderRulesTest, SideboardLegendsAreTheCommandersWhenScriptsSayWhichCanLead)
{
    server.hasLibrary = true;
    server.library.addScript("atraxa",
                             QString("Name:%1\nTypes:Legendary Creature Phyrexian Angel Horror\n").arg(COMMANDER_A));
    server.library.addScript("belief", "Name:Test Sorcery Alpha\nTypes:Sorcery\n");
    playerADeck = sideboardDeck({COMMANDER_A, "Test Sorcery Alpha"});
    startGame(true);

    Server_CardZone *command = zone(playerA, ZoneNames::COMMAND);
    ASSERT_EQ(command->getCards().size(), 1);
    EXPECT_EQ(command->getCards().first()->getName(), COMMANDER_A);
    EXPECT_EQ(zone(playerA, ZoneNames::SIDEBOARD)->getCards().size(), 1);
}

TEST_F(CommanderRulesTest, SideboardCompanionStaysOutOfCommandZoneWhenCommanderIsAlsoThere)
{
    // #3886: companions are legendary creatures too, so the sideboard must not treat one as a second commander.
    server.hasLibrary = true;
    server.library.addScript("atraxa",
                             QString("Name:%1\nTypes:Legendary Creature Phyrexian Angel Horror\n").arg(COMMANDER_A));
    server.library.addScript("companion", "Name:Test Companion\nTypes:Legendary Creature Bird\n"
                                          "K:Companion:YourStartingDeckContainsOnlyCreatures\n");
    playerADeck = sideboardDeck({COMMANDER_A, "Test Companion"});
    startGame(true);

    Server_CardZone *command = zone(playerA, ZoneNames::COMMAND);
    ASSERT_EQ(command->getCards().size(), 1);
    EXPECT_EQ(command->getCards().first()->getName(), COMMANDER_A);
    EXPECT_TRUE(command->getCards().first()->isCommander());
    EXPECT_EQ(playerA->getCommanders().size(), 1);
    EXPECT_NE(playerA->getCommanderTaxCounterId(command->getCards().first()), -1);

    Server_CardZone *sideboard = zone(playerA, ZoneNames::SIDEBOARD);
    ASSERT_EQ(sideboard->getCards().size(), 1);
    EXPECT_EQ(sideboard->getCards().first()->getName(), "Test Companion");
    EXPECT_FALSE(sideboard->getCards().first()->isCommander());
    EXPECT_EQ(playerA->getCommanderTaxCounterId(sideboard->getCards().first()), -1);
}

TEST_F(CommanderRulesTest, LoneSideboardCompanionStillBecomesCommander)
{
    server.hasLibrary = true;
    server.library.addScript("companion", "Name:Test Companion\nTypes:Legendary Creature Bird\n"
                                          "K:Companion:YourStartingDeckContainsOnlyCreatures\n");
    playerADeck = sideboardDeck({"Test Companion"});
    startGame(true);

    Server_CardZone *command = zone(playerA, ZoneNames::COMMAND);
    ASSERT_EQ(command->getCards().size(), 1);
    EXPECT_EQ(command->getCards().first()->getName(), "Test Companion");
    EXPECT_TRUE(command->getCards().first()->isCommander());
    EXPECT_EQ(playerA->getCommanders().size(), 1);
    EXPECT_TRUE(zone(playerA, ZoneNames::SIDEBOARD)->getCards().isEmpty());
}

TEST_F(CommanderRulesTest, AmbiguousSideboardStaysManual)
{
    // Two names and no scripts to tell them apart: nothing is guessed.
    playerADeck = sideboardDeck({COMMANDER_A, "Test Sorcery Alpha"});
    startGame(true);
    EXPECT_TRUE(zone(playerA, ZoneNames::COMMAND)->getCards().isEmpty());
    EXPECT_EQ(zone(playerA, ZoneNames::SIDEBOARD)->getCards().size(), 2);
}

TEST_F(CommanderRulesTest, CardMovedIntoCommandZoneBecomesPartner)
{
    startGame(true);
    Server_Card *partner = zone(playerA, ZoneNames::DECK)->getCards().first();
    ASSERT_FALSE(partner->isCommander());

    // The deck is a hidden zone, where the server reads card_id as a position, so move the top card by index.
    GameEventStorage ges;
    CardToMove top;
    top.set_card_id(0);
    const QList<const CardToMove *> cards = {&top};
    ASSERT_EQ(playerA->moveCard(ges, zone(playerA, ZoneNames::DECK), cards, zone(playerA, ZoneNames::COMMAND), 0, 0,
                                false, false, false),
              Response::RespOk);

    EXPECT_TRUE(partner->isCommander());
    EXPECT_EQ(playerA->getCommanders().size(), 2);
    EXPECT_NE(playerA->getCommanderTaxCounterId(partner), -1);
    EXPECT_NE(playerB->getCommanderDamageCounterId(partner), -1);
}

TEST_F(CommanderRulesTest, DeletingDamageCounterDropsMapping)
{
    startGame(true);
    const Server_Card *commander = commanderOf(playerA);
    const int damageId = playerB->getCommanderDamageCounterId(commander);
    ASSERT_NE(damageId, -1);

    Command_DelCounter del;
    del.set_counter_id(damageId);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ges.setForcedByJudge(playerB->getPlayerId());
    ASSERT_EQ(playerB->cmdDelCounter(del, rc, ges), Response::RespOk);
    EXPECT_EQ(playerB->getCommanderDamageCounterId(commander), -1);
}

// CR 704.6c, #4683: a seat cannot lower or delete the commander damage it has taken.
TEST_F(CommanderRulesTest, ASeatCannotTakeItsOwnCommanderDamageBack)
{
    startGame(true);
    const Server_Card *commander = commanderOf(playerA);
    const int damageId = playerB->getCommanderDamageCounterId(commander);
    ASSERT_NE(damageId, -1);
    GameEventStorage ges;
    ASSERT_EQ(incCounter(playerB, damageId, 5, ges), Response::RespOk);

    EXPECT_EQ(incCounter(playerB, damageId, -1, ges), Response::RespContextError);
    ResponseContainer rc(0);
    Command_SetCounter set;
    set.set_counter_id(damageId);
    set.set_value(0);
    EXPECT_EQ(playerB->cmdSetCounter(set, rc, ges), Response::RespContextError);
    Command_DelCounter del;
    del.set_counter_id(damageId);
    EXPECT_EQ(playerB->cmdDelCounter(del, rc, ges), Response::RespContextError);
    EXPECT_EQ(playerB->getCommanderDamageCounterId(commander), damageId);
    EXPECT_EQ(counterValue(playerB, damageId), 5);
    EXPECT_EQ(life(playerB), 35);
}

TEST_F(CommanderRulesTest, NoCommandZoneWithoutCommanderRules)
{
    startGame(false);
    EXPECT_EQ(zone(playerA, ZoneNames::COMMAND), nullptr);
    EXPECT_TRUE(playerA->getCommanders().isEmpty());
    EXPECT_EQ(life(playerA), 20);
}

TEST_F(CommanderRulesTest, ConcedeAndUnconcedeKeepCommanderDamageTracking)
{
    startGame(true, 3);
    const int damageFromA = playerB->getCommanderDamageCounterId(commanderOf(playerA));
    ASSERT_NE(damageFromA, -1);
    GameEventStorage ges;
    ASSERT_EQ(incCounter(playerB, damageFromA, 5, ges), Response::RespOk);
    ASSERT_EQ(life(playerB), 35);

    ResponseContainer rc(0);
    ASSERT_EQ(playerA->cmdConcede(Command_Concede(), rc, ges), Response::RespOk);
    ASSERT_TRUE(game->getGameStarted());
    EXPECT_EQ(counterValue(playerB, damageFromA), 5); // kept on the table while A is out

    ASSERT_EQ(playerA->cmdUnconcede(Command_Unconcede(), rc, ges), Response::RespOk);
    Server_Card *newCommander = commanderOf(playerA);
    ASSERT_NE(newCommander, nullptr);

    // B picks the same counter back up: no duplicate, and the 5 damage is still there.
    EXPECT_EQ(playerB->getCommanderDamageCounterId(newCommander), damageFromA);
    int damageCounters = 0;
    for (const Server_Counter *counter : playerB->getCounters()) {
        damageCounters += counter->getName().startsWith("Cmdr dmg") ? 1 : 0;
    }
    EXPECT_EQ(damageCounters, 2); // one each for A's and C's commanders

    // A tracks damage from both opposing commanders again, and it still reaches A's life.
    const int damageFromB = playerA->getCommanderDamageCounterId(commanderOf(playerB));
    ASSERT_NE(damageFromB, -1);
    EXPECT_NE(playerA->getCommanderDamageCounterId(commanderOf(playerC)), -1);
    ASSERT_EQ(incCounter(playerA, damageFromB, 3, ges), Response::RespOk);
    EXPECT_EQ(life(playerA), 37);

    // Damage from A's commander still mirrors onto B's life exactly once.
    ASSERT_EQ(incCounter(playerB, damageFromA, 1, ges), Response::RespOk);
    EXPECT_EQ(life(playerB), 34);
}

TEST_F(CommanderRulesTest, LifeAndPoisonLossNoticesFireOnceOnCrossing)
{
    startGame(true, 3);
    GameEventStorage ges;
    ASSERT_EQ(incCounter(playerB, Server_Player::LIFE_COUNTER_ID, -39, ges), Response::RespOk);
    EXPECT_TRUE(noticesOf(ges, Event_GameLogNotice::LIFE_LETHAL).isEmpty());
    ASSERT_EQ(incCounter(playerB, Server_Player::LIFE_COUNTER_ID, -1, ges), Response::RespOk);
    ASSERT_EQ(incCounter(playerB, Server_Player::LIFE_COUNTER_ID, -3, ges), Response::RespOk);
    EXPECT_EQ(noticesOf(ges, Event_GameLogNotice::LIFE_LETHAL).size(), 1);

    const int poisonId = playerB->getPoisonCounterId();
    ASSERT_NE(poisonId, -1);
    EXPECT_EQ(counterValue(playerB, poisonId), 0);
    ASSERT_EQ(incCounter(playerB, poisonId, 9, ges), Response::RespOk);
    EXPECT_TRUE(noticesOf(ges, Event_GameLogNotice::POISON_LETHAL).isEmpty());
    ASSERT_EQ(incCounter(playerB, poisonId, 2, ges), Response::RespOk);
    ASSERT_EQ(incCounter(playerB, poisonId, 1, ges), Response::RespOk);
    EXPECT_EQ(noticesOf(ges, Event_GameLogNotice::POISON_LETHAL).size(), 1);
}

TEST_F(CommanderRulesTest, CommanderDamageThatEmptiesLifeFiresBothNotices)
{
    startGame(true, 3);
    const int damageId = playerB->getCommanderDamageCounterId(commanderOf(playerA));
    GameEventStorage ges;
    ASSERT_EQ(incCounter(playerB, Server_Player::LIFE_COUNTER_ID, -19, ges), Response::RespOk);
    ASSERT_EQ(incCounter(playerB, damageId, 21, ges), Response::RespOk);
    EXPECT_EQ(life(playerB), 0);
    EXPECT_EQ(countLethalNotices(ges), 1);
    EXPECT_EQ(noticesOf(ges, Event_GameLogNotice::LIFE_LETHAL).size(), 1);
}

TEST_F(CommanderRulesTest, CommanderLeavingPlayAnnouncesZoneChange)
{
    startGame(true, 3);
    Server_Card *commander = commanderOf(playerA);
    const int taxId = playerA->getCommanderTaxCounterId(commander);
    const int counterCount = playerA->getCounters().size();
    GameEventStorage ges;

    move(playerA, commander, ZoneNames::COMMAND, ZoneNames::TABLE, ges);
    EXPECT_TRUE(noticesOf(ges, Event_GameLogNotice::COMMANDER_ZONE_CHANGE).isEmpty());

    move(playerA, commander, ZoneNames::TABLE, ZoneNames::GRAVE, ges);
    auto notices = noticesOf(ges, Event_GameLogNotice::COMMANDER_ZONE_CHANGE);
    ASSERT_EQ(notices.size(), 1);
    EXPECT_EQ(notices[0].card_id(), commander->getId());
    EXPECT_EQ(notices[0].zone_name(), ZoneNames::GRAVE);
    EXPECT_EQ(QString::fromStdString(notices[0].card_name()), COMMANDER_A);

    // Taking the offer: back to the command zone, with the same tax counter and no new notice.
    move(playerA, commander, ZoneNames::GRAVE, ZoneNames::COMMAND, ges);
    EXPECT_EQ(noticesOf(ges, Event_GameLogNotice::COMMANDER_ZONE_CHANGE).size(), 1);
    EXPECT_EQ(playerA->getCommanderTaxCounterId(commander), taxId);
    EXPECT_EQ(counterValue(playerA, taxId), 0) << "moving to the battlefield by hand was not a cast";
    EXPECT_EQ(playerA->getCounters().size(), counterCount);

    // Hand is hidden: the owner gets the card id, everyone else only the name.
    GameEventStorage handGes;
    move(playerA, commander, ZoneNames::COMMAND, ZoneNames::HAND, handGes);
    notices = noticesOf(handGes, Event_GameLogNotice::COMMANDER_ZONE_CHANGE);
    ASSERT_EQ(notices.size(), 2);
    EXPECT_EQ(notices[0].card_id(), commander->getId());
    EXPECT_EQ(notices[1].card_id(), -1);
}

TEST_F(CommanderRulesTest, MonarchDrawsOnceAtOwnEndStep)
{
    startGame(true, 3);
    Server_Player *monarch = activePlayer();
    ASSERT_NE(monarch, nullptr);
    ASSERT_EQ(setDesignation(monarch, Command_SetDesignation::MONARCH, monarch->getPlayerId()), Response::RespOk);
    EXPECT_EQ(game->getDesignationHolder(Command_SetDesignation::MONARCH), monarch->getPlayerId());

    const int before = handSize(monarch);
    game->setActivePhase(9);
    EXPECT_EQ(handSize(monarch), before);
    game->setActivePhase(10);
    EXPECT_EQ(handSize(monarch), before + 1);
    // Toggling back into the end step, then ending the turn, draws nothing more.
    game->setActivePhase(9);
    game->setActivePhase(10);
    game->nextTurn();
    EXPECT_EQ(handSize(monarch), before + 1);

    // Other players' end steps don't draw for the monarch.
    game->setActivePhase(10);
    game->nextTurn();
    game->nextTurn();
    EXPECT_EQ(handSize(monarch), before + 1);

    // Back on the monarch's turn, skipping straight to the next turn still draws once.
    ASSERT_EQ(activePlayer(), monarch);
    game->nextTurn();
    EXPECT_EQ(handSize(monarch), before + 2);
}

TEST_F(CommanderRulesTest, DesignationsAreExclusiveAndPassOnWhenHolderConcedes)
{
    startGame(true, 3);
    Server_Player *active = activePlayer();
    ASSERT_EQ(setDesignation(active, Command_SetDesignation::INITIATIVE, playerB->getPlayerId()), Response::RespOk);
    ASSERT_EQ(setDesignation(playerB, Command_SetDesignation::INITIATIVE, playerC->getPlayerId()), Response::RespOk);
    EXPECT_EQ(game->getDesignationHolder(Command_SetDesignation::INITIATIVE), playerC->getPlayerId());

    // The active player concedes holding the monarch: no end-step draw on cleared zones, and the
    // next active player takes it.
    ASSERT_EQ(setDesignation(active, Command_SetDesignation::MONARCH, active->getPlayerId()), Response::RespOk);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(active->cmdConcede(Command_Concede(), rc, ges), Response::RespOk);
    ASSERT_TRUE(game->getGameStarted());
    ASSERT_NE(activePlayer(), active);
    EXPECT_EQ(game->getDesignationHolder(Command_SetDesignation::MONARCH), game->getActivePlayer());

    // A non-active holder conceding hands it to the active player.
    Server_Player *holder = playerC == activePlayer() ? playerB : playerC;
    ASSERT_EQ(setDesignation(activePlayer(), Command_SetDesignation::INITIATIVE, holder->getPlayerId()),
              Response::RespOk);
    ASSERT_EQ(holder->cmdConcede(Command_Concede(), rc, ges), Response::RespOk);
    EXPECT_FALSE(game->getGameStarted()); // only one player left
}

TEST_F(CommanderRulesTest, HandSizeNoticeWhenTurnEndsAboveSeven)
{
    startGame(true, 3);
    Server_Player *player = activePlayer();
    GameEventStorage ges;
    player->drawCards(ges, 8);
    ASSERT_EQ(handSize(player), 8);
    uiA->notices.clear();
    game->nextTurn(true); // kept: the notice is what these tests check, the hold has its own test
    EXPECT_EQ(uiA->notices.count(Event_GameLogNotice::HAND_SIZE_EXCEEDED), 1);

    // Seven is fine.
    Server_Player *next = activePlayer();
    next->drawCards(ges, 7);
    uiA->notices.clear();
    game->nextTurn();
    EXPECT_EQ(uiA->notices.count(Event_GameLogNotice::HAND_SIZE_EXCEEDED), 0);
}

TEST_F(CommanderRulesTest, DesignationsNeedCommanderRules)
{
    startGame(false);
    EXPECT_EQ(setDesignation(playerA, Command_SetDesignation::MONARCH, playerA->getPlayerId()),
              Response::RespFunctionNotAllowed);
    // #2282: poison counters are not a Commander rule (CR 122.1f); every game has one.
    EXPECT_NE(playerA->getPoisonCounterId(), -1);
}

TEST_F(CommanderRulesTest, DeletingTaxCounterKeepsCommanderOwnershipAndSafeDetach)
{
    startGame(true, 3);
    Server_Card *commander = commanderOf(playerA);
    const int taxId = playerA->getCommanderTaxCounterId(commander);
    const int damageFromA = playerB->getCommanderDamageCounterId(commander);
    const quintptr commanderSerial = commander->getSerial(); // concede deletes the card, so keep only its serial
    ASSERT_NE(taxId, -1);
    ASSERT_NE(damageFromA, -1);

    Command_DelCounter del;
    del.set_counter_id(taxId);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(playerA->cmdDelCounter(del, rc, ges), Response::RespOk);
    EXPECT_EQ(playerA->getCommanderTaxCounterId(commander), -1);
    EXPECT_TRUE(playerA->ownsCommander(commander));

    // Zone-change return notices still fire even without the tax counter.
    move(playerA, commander, ZoneNames::COMMAND, ZoneNames::GRAVE, ges);
    EXPECT_EQ(noticesOf(ges, Event_GameLogNotice::COMMANDER_ZONE_CHANGE).size(), 1);

    // Conceding still detaches the commander cleanly from opponents, and unconceding reattaches it.
    ASSERT_EQ(playerA->cmdConcede(Command_Concede(), rc, ges), Response::RespOk);
    EXPECT_EQ(playerB->getCommanderDamageCounterIdBySerial(commanderSerial), -1);
    ASSERT_EQ(playerA->cmdUnconcede(Command_Unconcede(), rc, ges), Response::RespOk);
    EXPECT_EQ(playerB->getCommanderDamageCounterId(commanderOf(playerA)), damageFromA);
}

TEST_F(CommanderRulesTest, DetachedDamageCounterStillMirrorsLifeAndCleansUpOnDelete)
{
    startGame(true, 3);
    const int damageFromA = playerB->getCommanderDamageCounterId(commanderOf(playerA));
    ASSERT_NE(damageFromA, -1);

    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(playerA->cmdConcede(Command_Concede(), rc, ges), Response::RespOk);

    // Adjusting the detached damage counter still lowers life and fires lethal at 21.
    ASSERT_EQ(incCounter(playerB, damageFromA, 21, ges), Response::RespOk);
    EXPECT_EQ(life(playerB), 19);
    EXPECT_EQ(countLethalNotices(ges), 1);

    // Deleting the detached damage counter forgets it, so a newly created counter reusing its id is not hijacked.
    Command_DelCounter del;
    del.set_counter_id(damageFromA);
    ges.setForcedByJudge(playerB->getPlayerId());
    ASSERT_EQ(playerB->cmdDelCounter(del, rc, ges), Response::RespOk);

    Command_CreateCounter create;
    create.set_counter_name("energy");
    create.set_value(3);
    create.set_radius(20);
    ASSERT_EQ(playerB->cmdCreateCounter(create, rc, ges), Response::RespOk);

    ASSERT_EQ(playerA->cmdUnconcede(Command_Unconcede(), rc, ges), Response::RespOk);
    const int reattachedId = playerB->getCommanderDamageCounterId(commanderOf(playerA));
    ASSERT_NE(reattachedId, -1);
    EXPECT_NE(playerB->getCounters().value(reattachedId)->getName(), "energy");
}

TEST_F(CommanderRulesTest, StolenCommanderInOpponentCommandZoneIsNotReregistered)
{
    startGame(true, 3);
    Server_Card *commanderA = commanderOf(playerA);
    GameEventStorage ges;
    move(playerA, commanderA, ZoneNames::COMMAND, ZoneNames::TABLE, ges);

    // Transfer control of A's commander onto B's battlefield, then B moves it into B's command zone.
    CardToMove giveControl;
    giveControl.set_card_id(commanderA->getId());
    const QList<const CardToMove *> giveCards = {&giveControl};
    ASSERT_EQ(playerA->moveCard(ges, zone(playerA, ZoneNames::TABLE), giveCards, zone(playerB, ZoneNames::TABLE), 0, 0,
                                false, false, false),
              Response::RespOk);

    CardToMove toCommand;
    toCommand.set_card_id(commanderA->getId());
    const QList<const CardToMove *> toCommandCards = {&toCommand};
    ASSERT_EQ(playerB->moveCard(ges, zone(playerB, ZoneNames::TABLE), toCommandCards, zone(playerB, ZoneNames::COMMAND),
                                0, 0, false, false, false),
              Response::RespOk);
    EXPECT_FALSE(playerB->ownsCommander(commanderA));
    EXPECT_EQ(playerB->getCommanderTaxCounterId(commanderA), -1);
    EXPECT_EQ(playerA->getCommanderDamageCounterId(commanderA), -1);
}

TEST_F(CommanderRulesTest, MultiCardMoveToLibraryEmitsZoneChangeAfterAllMovesWithFinalPosition)
{
    startGame(true, 3);
    Server_Card *commander = commanderOf(playerA);
    GameEventStorage ges;
    move(playerA, commander, ZoneNames::COMMAND, ZoneNames::TABLE, ges);

    // Put a second card on the battlefield, then move both to the top of the library in one command.
    Server_Card *other = zone(playerA, ZoneNames::DECK)->getCards().first();
    CardToMove drawTop;
    drawTop.set_card_id(0);
    const QList<const CardToMove *> topList = {&drawTop};
    ASSERT_EQ(playerA->moveCard(ges, zone(playerA, ZoneNames::DECK), topList, zone(playerA, ZoneNames::TABLE), 0, 0,
                                false, false, false),
              Response::RespOk);

    GameEventStorage batchGes;
    CardToMove moveCommander;
    moveCommander.set_card_id(commander->getId());
    CardToMove moveOther;
    moveOther.set_card_id(other->getId());
    const QList<const CardToMove *> batch = {&moveCommander, &moveOther};
    ASSERT_EQ(playerA->moveCard(batchGes, zone(playerA, ZoneNames::TABLE), batch, zone(playerA, ZoneNames::DECK), 0, 0,
                                false, false, false),
              Response::RespOk);

    int lastMoveIdx = -1;
    int firstNoticeIdx = -1;
    const auto &events = batchGes.getGameEventList();
    for (int i = 0; i < events.size(); ++i) {
        const GameEvent &ev = events[i]->getGameEvent();
        if (ev.HasExtension(Event_MoveCard::ext)) {
            lastMoveIdx = i;
        }
        if (ev.HasExtension(Event_GameLogNotice::ext) &&
            ev.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::COMMANDER_ZONE_CHANGE &&
            firstNoticeIdx == -1) {
            firstNoticeIdx = i;
        }
    }
    ASSERT_NE(lastMoveIdx, -1);
    ASSERT_NE(firstNoticeIdx, -1);
    EXPECT_GT(firstNoticeIdx, lastMoveIdx);

    auto notices = noticesOf(batchGes, Event_GameLogNotice::COMMANDER_ZONE_CHANGE);
    ASSERT_EQ(notices.size(), 2);
    const int finalIndex = static_cast<int>(zone(playerA, ZoneNames::DECK)->getCards().indexOf(commander));
    EXPECT_EQ(notices[0].card_id(), commander->getId());
    EXPECT_EQ(notices[0].value(), finalIndex);
    // Others receive neither card_id nor position.
    EXPECT_EQ(notices[1].card_id(), -1);
    EXPECT_FALSE(notices[1].has_value());
}

TEST_F(CommanderRulesTest, DrawingTuckedCommanderEmitsZoneChangeNotice)
{
    startGame(true, 3);
    Server_Card *commander = commanderOf(playerA);
    GameEventStorage ges;
    move(playerA, commander, ZoneNames::COMMAND, ZoneNames::DECK, ges);
    ASSERT_EQ(zone(playerA, ZoneNames::DECK)->getCards().first(), commander);

    GameEventStorage drawGes;
    ASSERT_EQ(playerA->drawCards(drawGes, 1), Response::RespOk);
    auto notices = noticesOf(drawGes, Event_GameLogNotice::COMMANDER_ZONE_CHANGE);
    ASSERT_EQ(notices.size(), 2);
    EXPECT_EQ(notices[0].card_id(), commander->getId());
    EXPECT_EQ(notices[0].zone_name(), ZoneNames::HAND);
    EXPECT_EQ(notices[1].card_id(), -1);
    EXPECT_FALSE(notices[1].has_value());
}

TEST_F(CommanderRulesTest, MonarchWithEmptyLibraryEmitsEmptyLibraryDrawNotice)
{
    startGame(true, 3);
    Server_Player *monarch = activePlayer();
    ASSERT_EQ(setDesignation(monarch, Command_SetDesignation::MONARCH, monarch->getPlayerId()), Response::RespOk);

    GameEventStorage ges;
    const int remaining = static_cast<int>(zone(monarch, ZoneNames::DECK)->getCards().size());
    ASSERT_EQ(monarch->drawCards(ges, remaining), Response::RespOk);
    ASSERT_TRUE(zone(monarch, ZoneNames::DECK)->getCards().isEmpty());

    uiA->notices.clear();
    game->setActivePhase(10);
    EXPECT_EQ(uiA->notices.count(Event_GameLogNotice::MONARCH_DRAW), 0);
    EXPECT_EQ(uiA->notices.count(Event_GameLogNotice::EMPTY_LIBRARY_DRAW), 1);

    // Re-entering the end step or ending the turn does not emit a duplicate notice.
    game->setActivePhase(9);
    game->setActivePhase(10);
    game->nextTurn();
    EXPECT_EQ(uiA->notices.count(Event_GameLogNotice::EMPTY_LIBRARY_DRAW), 1);
}

TEST_F(CommanderRulesTest, ActiveMonarchConcedingClearsBeforeAssigningNextPlayer)
{
    startGame(true, 3);
    Server_Player *active = activePlayer();
    ASSERT_EQ(setDesignation(active, Command_SetDesignation::MONARCH, active->getPlayerId()), Response::RespOk);
    uiB->monarchChanges.clear();

    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(active->cmdConcede(Command_Concede(), rc, ges), Response::RespOk);
    ASSERT_GE(uiB->monarchChanges.size(), 2);
    EXPECT_EQ(uiB->monarchChanges[0], (QPair<int, bool>{active->getPlayerId(), false}));
    EXPECT_EQ(uiB->monarchChanges[1], (QPair<int, bool>{game->getActivePlayer(), true}));
}

TEST_F(CommanderRulesTest, HighestD20RollTakesTheFirstTurn)
{
    D20Rng d20Rng;
    d20Rng.d20 = {7, 15, 12}; // A, B, C in seat order
    rng = &d20Rng;
    startGame(true, 3);

    EXPECT_EQ(game->getActivePlayer(), playerB->getPlayerId());
    const QList<QPair<int, int>> expected = {
        {playerA->getPlayerId(), 7}, {playerB->getPlayerId(), 15}, {playerC->getPlayerId(), 12}};
    EXPECT_EQ(uiA->rolls, expected);
    rng = &testRng;
}

TEST_F(CommanderRulesTest, TiedHighestRollsRollAgain)
{
    D20Rng d20Rng;
    d20Rng.d20 = {18, 3, 18, 9, 16}; // A and C tie on 18; C wins the reroll
    rng = &d20Rng;
    startGame(true, 3);

    EXPECT_EQ(game->getActivePlayer(), playerC->getPlayerId());
    ASSERT_EQ(uiB->rolls.size(), 5);
    EXPECT_EQ(uiB->rolls.at(3), qMakePair(playerA->getPlayerId(), 9));
    EXPECT_EQ(uiB->rolls.at(4), qMakePair(playerC->getPlayerId(), 16));
    rng = &testRng;
}

TEST_F(CommanderRulesTest, NoRollOffWithoutCommanderRules)
{
    startGame(false);
    EXPECT_TRUE(uiA->rolls.isEmpty());
}

} // namespace
