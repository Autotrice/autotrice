/** @file monarch_draw_test.cpp
 *  @brief The monarch's end-step draw is left to the player when a draw replacement could apply to it
 *         (CR 121.6, 614.11, 726). Scripts are made-up cards in Forge syntax.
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
#include "game/server_turn_service.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_inc_counter.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_designation.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_joined.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_game_state_changed.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/server_message.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/protocol/pb/session_event.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_spec.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// Grouped in movecard_suite (movecard_rng.cpp defines RNG_Abstract *rng).

namespace
{

// The first-player d20 roll-off gives seat 0 the highest roll; everything else is the lowest value.
class LowestRng : public RNG_Abstract
{
public:
    QList<int> d20 = {20, 1, 1};
    unsigned int rand(int min, int max) override
    {
        if (min == 1 && max == 20 && !d20.isEmpty()) {
            return static_cast<unsigned int>(d20.takeFirst());
        }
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
    void sendProtocolItem(const GameEventContainer &container) override
    {
        for (const GameEvent &event : container.event_list()) {
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                all.append(event.GetExtension(Event_GameLogNotice::ext));
            }
        }
    }
    QList<Event_GameLogNotice> all;
    int count(Event_GameLogNotice::NoticeType type) const
    {
        int n = 0;
        for (const Event_GameLogNotice &notice : all) {
            n += notice.notice_type() == type ? 1 : 0;
        }
        return n;
    }
    QList<Event_GameLogNotice> ofType(Event_GameLogNotice::NoticeType type) const
    {
        QList<Event_GameLogNotice> result;
        for (const Event_GameLogNotice &notice : all) {
            if (notice.notice_type() == type) {
                result.append(notice);
            }
        }
        return result;
    }
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

class ReconnectServer : public FakeServer
{
public:
    using Server::addRoom;
    rules::CardScriptLibrary library;
    int getMaxGameInactivityTime() const override
    {
        return 120;
    }
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

const char *kScripts[][2] = {
    {"reflection", "Name:Test Reflection\nManaCost:4 U U U\nTypes:Enchantment\n"
                   "R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ DrawTwo\n"
                   "SVar:DrawTwo:DB$ Draw | Defined$ You | NumCards$ 2\n"},
    {"maniac", "Name:Test Maniac\nManaCost:2 U\nTypes:Creature Human Wizard\nPT:2/2\n"
               "R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | IsPresent$ Card.YouOwn | "
               "PresentZone$ Library | PresentCompare$ EQ0 | ReplaceWith$ Win\n"
               "SVar:Win:DB$ WinsGame | Defined$ You\n"},
    {"winrep", "Name:Test Win Rep\nManaCost:1 U\nTypes:Enchantment\n"
               "R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ Win\n"
               "SVar:Win:DB$ WinsGame | Defined$ You\n"},
    {"oddrep", "Name:Test Odd Rep\nManaCost:1 U\nTypes:Enchantment\n"
               "R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ Body\n"
               "SVar:Body:DB$ MadeUpApi | Defined$ You\n"},
    {"dredger", "Name:Test Dredger\nManaCost:2 B\nTypes:Creature Imp\nPT:1/2\nK:Dredge:5\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Reflection", "Test Maniac", "Test Dredger", "Test Win Rep", "Test Odd Rep"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 23; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class MonarchDrawTest : public ::testing::Test
{
protected:
    static constexpr int kEndStep = 10;
    LowestRng testRng;
    ReconnectServer server;
    Server_Room *room = nullptr;
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};
    ResponseContainer rc{0};
    int playerCount = 2;

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        room = new Server_Room(0, 0, "Main", "", "", "", false, "", {}, &server);
        server.addRoom(room);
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

    void startGame()
    {
        GameConfig config{.creatorInfo = users[0],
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
                          .startingLifeTotal = 40,
                          .shareDecklistsOnLoad = false,
                          .shufflePlayers = false,
                          .commanderRules = true,
                          .automateCardEffects = true};
        game = new Server_Game(config, room);
        room->addGame(game);
        for (int i = 0; i < playerCount; ++i) {
            game->addPlayer(uis[i], rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < playerCount; ++i) {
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
        ASSERT_EQ(game->turn().getActivePlayer(), players[0]->getPlayerId());
        GameEventStorage ges;
        game->setDesignationHolder(Command_SetDesignation::MONARCH, players[0]->getPlayerId(), ges);
        ASSERT_EQ(game->getDesignationHolder(Command_SetDesignation::MONARCH), players[0]->getPlayerId());
        for (auto *ui : uis) {
            ui->all.clear();
        }
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static int size(Server_Player *player, const char *name)
    {
        return static_cast<int>(zone(player, name)->getCards().size());
    }

    /// Moves the card called @p name (from the library or the hand) of @p player into @p destination.
    static void put(Server_Player *player, const QString &name, const char *destination)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int index = 0; index < cards.size(); ++index) {
                if (cards[index]->getName() != name) {
                    continue;
                }
                CardToMove move;
                move.set_card_id(from == ZoneNames::DECK ? index : cards[index]->getId());
                GameEventStorage ges;
                ASSERT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, destination), 0, 0),
                          Response::RespOk);
                return;
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
    }

    static void emptyLibrary(Server_Player *player)
    {
        GameEventStorage ges;
        ASSERT_EQ(player->drawCards(ges, size(player, ZoneNames::DECK)), Response::RespOk);
        ASSERT_EQ(size(player, ZoneNames::DECK), 0);
    }

    int refusals() const
    {
        return uis[0]->count(Event_GameLogNotice::RESOLVE_REFUSED);
    }

    /// The one refusal sent for the monarch's draw; every field a client reads is checked.
    void expectOneRefusalNaming(const char *card)
    {
        const auto list = uis[0]->ofType(Event_GameLogNotice::RESOLVE_REFUSED);
        ASSERT_EQ(list.size(), 1);
        EXPECT_EQ(list[0].card_name(), "Monarch draw");
        EXPECT_FALSE(list[0].has_card_id());
        EXPECT_NE(QString::fromStdString(list[0].reason()).indexOf(QLatin1String(card)), -1) << list[0].reason();
        EXPECT_NE(QString::fromStdString(list[0].reason()).indexOf(QLatin1String("draw by hand")), -1);
        EXPECT_EQ(uis[0]->count(Event_GameLogNotice::MONARCH_DRAW), 0);
        EXPECT_EQ(uis[0]->count(Event_GameLogNotice::EMPTY_LIBRARY_DRAW), 0);
    }
};

TEST_F(MonarchDrawTest, ThoughtReflectionDoublesTheMonarchDraw)
{
    startGame();
    put(players[0], "Test Reflection", ZoneNames::TABLE);
    const int hand = size(players[0], ZoneNames::HAND);
    const int library = size(players[0], ZoneNames::DECK);
    game->turn().setActivePhase(kEndStep);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), hand + 2);
    EXPECT_EQ(size(players[0], ZoneNames::DECK), library - 2);
    EXPECT_EQ(uis[0]->count(Event_GameLogNotice::MONARCH_DRAW), 1);
    EXPECT_EQ(refusals(), 0);
}

TEST_F(MonarchDrawTest, OpponentsThoughtReflectionDoesNotStopTheDraw)
{
    playerCount = 3;
    startGame();
    put(players[2], "Test Reflection", ZoneNames::TABLE);
    const int hand = size(players[0], ZoneNames::HAND);
    game->turn().setActivePhase(kEndStep);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), hand + 1);
    EXPECT_EQ(uis[0]->count(Event_GameLogNotice::MONARCH_DRAW), 1);
    EXPECT_EQ(refusals(), 0);
}

TEST_F(MonarchDrawTest, EmptyLibraryWithLaboratoryManiacOffersTheDrawInsteadOfAnnouncingALoss)
{
    startGame();
    put(players[0], "Test Maniac", ZoneNames::TABLE);
    emptyLibrary(players[0]);
    uis[0]->all.clear();
    game->turn().setActivePhase(kEndStep);
    // The Win body replaces the draw, so the draw is offered on the stack and no loss is announced.
    EXPECT_EQ(uis[0]->count(Event_GameLogNotice::EMPTY_LIBRARY_DRAW), 0);
    EXPECT_EQ(uis[0]->count(Event_GameLogNotice::MONARCH_DRAW), 0);
    EXPECT_EQ(refusals(), 0);
    EXPECT_EQ(uis[0]->count(Event_GameLogNotice::TRIGGER_OFFERED), 1);
    ASSERT_EQ(size(players[0], ZoneNames::STACK), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().first()->getOfferedTriggerSvar(),
              effecthandlers::kMonarchDrawSvar);
}

TEST_F(MonarchDrawTest, BodyReplacementOffersOneDrawEvenWhenTheEndStepIsReentered)
{
    startGame();
    put(players[0], "Test Win Rep", ZoneNames::TABLE);
    const int hand = size(players[0], ZoneNames::HAND);
    const int library = size(players[0], ZoneNames::DECK);
    game->turn().setActivePhase(kEndStep);
    game->turn().setActivePhase(9);
    game->turn().setActivePhase(kEndStep);
    game->turn().nextTurn();
    EXPECT_EQ(uis[0]->count(Event_GameLogNotice::TRIGGER_OFFERED), 1);
    EXPECT_EQ(size(players[0], ZoneNames::STACK), 1);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), hand);
    EXPECT_EQ(size(players[0], ZoneNames::DECK), library);
    EXPECT_EQ(uis[0]->count(Event_GameLogNotice::MONARCH_DRAW), 0);
    EXPECT_EQ(refusals(), 0);
}

TEST_F(MonarchDrawTest, ResolvingTheOfferRunsTheBodyNotAPlainDraw)
{
    startGame();
    put(players[0], "Test Win Rep", ZoneNames::TABLE);
    const int library = size(players[0], ZoneNames::DECK);
    const int hand = size(players[0], ZoneNames::HAND);
    game->turn().setActivePhase(kEndStep);
    ASSERT_EQ(size(players[0], ZoneNames::STACK), 1);
    Server_Card *offer = zone(players[0], ZoneNames::STACK)->getCards().first();
    Command_ResolveCard cmd;
    cmd.set_card_id(offer->getId());
    ResponseContainer resolveRc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdResolveCard(cmd, resolveRc, ges), Response::RespOk);
    EXPECT_EQ(size(players[0], ZoneNames::DECK), library); // the replaced draw did not draw
    EXPECT_EQ(size(players[0], ZoneNames::HAND), hand);
}

TEST_F(MonarchDrawTest, BodyReplacementOffersTheDrawInAThreePlayerGame)
{
    playerCount = 3;
    startGame();
    put(players[0], "Test Win Rep", ZoneNames::TABLE);
    const int hand = size(players[0], ZoneNames::HAND);
    game->turn().setActivePhase(kEndStep);
    EXPECT_EQ(uis[0]->count(Event_GameLogNotice::TRIGGER_OFFERED), 1);
    EXPECT_EQ(size(players[0], ZoneNames::STACK), 1);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), hand);
    EXPECT_EQ(size(players[1], ZoneNames::STACK), 0);
    EXPECT_EQ(size(players[2], ZoneNames::STACK), 0);
}

TEST_F(MonarchDrawTest, OpponentsBodyReplacementDoesNotOfferInAThreePlayerGame)
{
    playerCount = 3;
    startGame();
    put(players[2], "Test Win Rep", ZoneNames::TABLE);
    const int hand = size(players[0], ZoneNames::HAND);
    game->turn().setActivePhase(kEndStep);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), hand + 1);
    EXPECT_EQ(size(players[0], ZoneNames::STACK), 0);
    EXPECT_EQ(uis[0]->count(Event_GameLogNotice::MONARCH_DRAW), 1);
}

TEST_F(MonarchDrawTest, UnsupportedBodyStaysRefused)
{
    startGame();
    put(players[0], "Test Odd Rep", ZoneNames::TABLE);
    const int hand = size(players[0], ZoneNames::HAND);
    game->turn().setActivePhase(kEndStep);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), hand);
    EXPECT_EQ(size(players[0], ZoneNames::STACK), 0);
    expectOneRefusalNaming("Test Odd Rep");
}

TEST_F(MonarchDrawTest, LaboratoryManiacWithCardsInLibraryStillDraws)
{
    startGame();
    put(players[0], "Test Maniac", ZoneNames::TABLE);
    const int hand = size(players[0], ZoneNames::HAND);
    game->turn().setActivePhase(kEndStep);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), hand + 1);
    EXPECT_EQ(uis[0]->count(Event_GameLogNotice::MONARCH_DRAW), 1);
    EXPECT_EQ(refusals(), 0);
}

TEST_F(MonarchDrawTest, DredgeInGraveyardLeavesTheDraw)
{
    startGame();
    put(players[0], "Test Dredger", ZoneNames::GRAVE);
    ASSERT_GE(size(players[0], ZoneNames::DECK), 5);
    const int hand = size(players[0], ZoneNames::HAND);
    game->turn().setActivePhase(kEndStep);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), hand);
    expectOneRefusalNaming("Test Dredger");
}

TEST_F(MonarchDrawTest, DredgeWithTooFewCardsInLibraryStillDraws)
{
    startGame();
    put(players[0], "Test Dredger", ZoneNames::GRAVE);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->drawCards(ges, size(players[0], ZoneNames::DECK) - 4), Response::RespOk);
    ASSERT_EQ(size(players[0], ZoneNames::DECK), 4);
    const int hand = size(players[0], ZoneNames::HAND);
    uis[0]->all.clear();
    game->turn().setActivePhase(kEndStep);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), hand + 1);
    EXPECT_EQ(refusals(), 0);
}

TEST_F(MonarchDrawTest, NoReplacementStillDraws)
{
    startGame();
    const int hand = size(players[0], ZoneNames::HAND);
    game->turn().setActivePhase(kEndStep);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), hand + 1);
    EXPECT_EQ(uis[0]->count(Event_GameLogNotice::MONARCH_DRAW), 1);
    EXPECT_EQ(refusals(), 0);
}

TEST_F(MonarchDrawTest, EmptyLibraryWithoutReplacementStillAnnounces)
{
    startGame();
    emptyLibrary(players[0]);
    uis[0]->all.clear();
    game->turn().setActivePhase(kEndStep);
    EXPECT_EQ(uis[0]->count(Event_GameLogNotice::EMPTY_LIBRARY_DRAW), 1);
    EXPECT_EQ(uis[0]->count(Event_GameLogNotice::MONARCH_DRAW), 0);
    EXPECT_EQ(refusals(), 0);
}

TEST_F(MonarchDrawTest, OneNoticeWhenTheEndStepIsSkippedOrReentered)
{
    startGame();
    put(players[0], "Test Dredger", ZoneNames::GRAVE);
    // The turn ends without the end step being entered: one notice from nextTurn.
    game->turn().nextTurn();
    EXPECT_EQ(refusals(), 1);

    // Back to the monarch's turn: entering the end step, re-entering it and ending the turn is one notice.
    game->turn().nextTurn();
    ASSERT_EQ(game->turn().getActivePlayer(), players[0]->getPlayerId());
    const int before = refusals();
    game->turn().setActivePhase(kEndStep);
    game->turn().setActivePhase(9);
    game->turn().setActivePhase(kEndStep);
    game->turn().nextTurn();
    EXPECT_EQ(refusals(), before + 1);
}

} // namespace
