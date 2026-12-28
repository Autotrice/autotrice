/** @file draw_handler_test.cpp
 *  @brief Draw handler (effects/draw_handler.cpp): the questions of several drawers come one drawer at a time, and a
 *         later Draw link sees the cards an earlier link's replacement body took. Made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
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

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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
    void sendProtocolItem(const GameEventContainer &container) override
    {
        for (const GameEvent &event : container.event_list()) {
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                notices.append(event.GetExtension(Event_GameLogNotice::ext));
            }
            if (event.HasExtension(Event_PromptRequest::ext)) {
                const auto &req = event.GetExtension(Event_PromptRequest::ext);
                if (req.prompt().options_size() > 0) {
                    prompts.append(req);
                }
            }
        }
    }
    void sendProtocolItem(const RoomEvent &) override
    {
    }

    QList<Event_GameLogNotice> notices;
    QList<Event_PromptRequest> prompts;
    int noticeCount(Event_GameLogNotice::NoticeType type) const
    {
        int n = 0;
        for (const auto &notice : notices) {
            if (notice.notice_type() == type) {
                ++n;
            }
        }
        return n;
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
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"maybeupto", "Name:Test May Upto\nManaCost:1\nTypes:Sorcery\nA:SP$ Draw | Defined$ Player | NumCards$ 2 | "
                  "OptionalDecider$ True | Upto$ True\n"},
    {"twice", "Name:Test Two Draws\nManaCost:1\nTypes:Sorcery\nA:SP$ Draw | Defined$ You | NumCards$ 1 | SubAbility$ "
              "DBDraw\nSVar:DBDraw:DB$ Draw | Defined$ You | NumCards$ 1\n"},
    {"conundrum", "Name:Test Conundrum\nManaCost:3 U\nTypes:Creature Spirit\nPT:5/5\n"
                  "R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | IsPresent$ Card.YouOwn | "
                  "PresentZone$ Library | PresentCompare$ EQ0 | Prevent$ True\n"},
    {"opponents", "Name:Test Opponents\nManaCost:1 U\nTypes:Enchantment\n"
                  "R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ OppDraws\n"
                  "SVar:OppDraws:DB$ Draw | Defined$ Opponent | NumCards$ 1\n"},
};

const char *kExtraScripts[][2] = {
    {"bodymayupto", "Name:Test Body May Upto\nManaCost:1 U\nTypes:Enchantment\n"
                    "R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ Gain\n"
                    "SVar:Gain:DB$ GainLife | Defined$ You | LifeAmount$ 1 | SubAbility$ MayDraw\n"
                    "SVar:MayDraw:DB$ Draw | Defined$ You | NumCards$ 2 | OptionalDecider$ True | Upto$ True | "
                    "RememberDrawn$ True | SubAbility$ DBClean\nSVar:DBClean:DB$ Cleanup | ClearRemembered$ True\n"},
    {"bodyabstain", "Name:Test Body Abstain\nManaCost:1 U\nTypes:Enchantment\n"
                    "R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ Gain\n"
                    "SVar:Gain:DB$ GainLife | Defined$ You | LifeAmount$ 1 | SubAbility$ First\n"
                    "SVar:First:DB$ Draw | Defined$ Opponent | NumCards$ 1 | RememberDrawn$ True | SubAbility$ Rest\n"
                    "SVar:Rest:DB$ Draw | Defined$ OppNonRememberedOwner | NumCards$ 1 | SubAbility$ DBClean\n"
                    "SVar:DBClean:DB$ Cleanup | ClearRemembered$ True\n"},
    {"gainbody", "Name:Test Gain Body\nManaCost:1 U\nTypes:Enchantment\n"
                 "R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ Gain\n"
                 "SVar:Gain:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    {"remembody", "Name:Test Remember Body\nManaCost:1 U\nTypes:Enchantment\n"
                  "R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ Mem\n"
                  "SVar:Mem:DB$ GainLife | Defined$ You | LifeAmount$ 1 | SubAbility$ DBDraw\n"
                  "SVar:DBDraw:DB$ Draw | Defined$ Opponent | NumCards$ 1 | RememberDrawn$ True | SubAbility$ DBLife\n"
                  "SVar:DBLife:DB$ GainLife | Defined$ You | LifeAmount$ X\nSVar:X:Count$RememberedSize\n"},
    {"bodythenopp", "Name:Test Body Then Opp\nManaCost:1\nTypes:Sorcery\nA:SP$ Draw | Defined$ You | NumCards$ 1 | "
                    "SubAbility$ DBOpp\nSVar:DBOpp:DB$ Draw | Defined$ Opponent | NumCards$ 1 | RememberDrawn$ True\n"},
    {"onedraw", "Name:Test One Draw\nManaCost:1\nTypes:Sorcery\nA:SP$ Draw | Defined$ You | NumCards$ 1\n"},
    {"mayuptorem",
     "Name:Test May Upto Remember\nManaCost:1\nTypes:Sorcery\nA:SP$ Draw | Defined$ Player | NumCards$ 1 | "
     "OptionalDecider$ True | Upto$ True | RememberDrawn$ True\n"},
    {"mayupto2", "Name:Test May Upto Two\nManaCost:1\nTypes:Sorcery\nA:SP$ Draw | Defined$ Player | NumCards$ 1 | "
                 "OptionalDecider$ True | Upto$ True\n"},
    {"testbodyplainupto", "Name:Test Body Plain Upto\nManaCost:1 U\nTypes:Enchantment\n"
                          "R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ Gain\n"
                          "SVar:Gain:DB$ GainLife | Defined$ You | LifeAmount$ 1 | SubAbility$ Plain\n"
                          "SVar:Plain:DB$ Draw | Defined$ You | NumCards$ 2 | Upto$ True"},
    {"testbodyplainoptional", "Name:Test Body Plain Optional\nManaCost:1 U\nTypes:Enchantment\n"
                              "R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ Gain\n"
                              "SVar:Gain:DB$ GainLife | Defined$ You | LifeAmount$ 1 | SubAbility$ Plain\n"
                              "SVar:Plain:DB$ Draw | Defined$ You | NumCards$ 2 | OptionalDecider$ True"},
    {"testbodyplainreveal", "Name:Test Body Plain Reveal\nManaCost:1 U\nTypes:Enchantment\n"
                            "R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ Gain\n"
                            "SVar:Gain:DB$ GainLife | Defined$ You | LifeAmount$ 1 | SubAbility$ Plain\n"
                            "SVar:Plain:DB$ Draw | Defined$ You | NumCards$ 2 | Reveal$ True"},
    {"bodymilldraw", "Name:Test Body Mill Draw\nManaCost:1 U\nTypes:Enchantment\n"
                     "R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ MillIt\n"
                     "SVar:MillIt:DB$ Mill | Defined$ Opponent | NumCards$ 1 | SubAbility$ DrawIt\n"
                     "SVar:DrawIt:DB$ Draw | Defined$ Opponent | NumCards$ 1 | RememberDrawn$ True | SubAbility$ Put\n"
                     "SVar:Put:DB$ ChangeZone | Defined$ Remembered | Origin$ Hand | Destination$ Battlefield | "
                     "SubAbility$ DBClean\nSVar:DBClean:DB$ Cleanup | ClearRemembered$ True\n"},
    {"familiar", "Name:Test Familiar\nManaCost:1 U\nTypes:Creature Bird\nPT:1/1\n"
                 "R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ FamDraw | "
                 "Optional$ True\nSVar:FamDraw:DB$ Draw | Defined$ You | NumCards$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Bear", "Test May Upto", "Test Two Draws", "Test Conundrum", "Test Opponents", "Test Gain Body",
          "Test Body May Upto", "Test Body Abstain", "Test Remember Body", "Test Body Then Opp", "Test May Upto Two",
          "Test May Upto Remember", "Test Familiar", "Test One Draw", "Test Body Plain Upto",
          "Test Body Plain Optional", "Test Body Plain Reveal", "Test Body Mill Draw"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class DrawBodyTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room *room = nullptr;
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};
    ResponseContainer rc{0};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (const auto &[path, text] : kExtraScripts) {
            server.library.addScript(path, text);
        }
        server.library.addTokenScript("c_a_treasure_sac", "Name:Treasure Token\nTypes:Artifact Treasure\n"
                                                          "A:AB$ Mana | Cost$ Sac<1/CARDNAME> | Produced$ Any\n");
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
                          .automateCardEffects = true};
        game = new Server_Game(config, room);
        room->addGame(game);
        for (int i = 0; i < 3; ++i) {
            game->addPlayer(uis[i], rc, GameRoleInfo{}, false);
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
        game->setActivePhase(3);
        for (auto *ui : uis) {
            ui->notices.clear();
            ui->prompts.clear();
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

    static void leaveInLibrary(Server_Player *player, int left)
    {
        GameEventStorage ges;
        ASSERT_EQ(player->drawCards(ges, size(player, ZoneNames::DECK) - left), Response::RespOk);
        ASSERT_EQ(size(player, ZoneNames::DECK), left);
    }

    Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        const auto code = player->cmdResolveCard(cmd, rc, ges);
        ges.sendToGame(game);
        return code;
    }

    Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        const auto code = player->cmdUndoResolve(cmd, rc, ges);
        ges.sendToGame(game);
        return code;
    }

    Event_PromptRequest lastPrompt(const GameEventStorage &ges) const
    {
        Event_PromptRequest found = uis[0]->prompts.isEmpty() ? Event_PromptRequest() : uis[0]->prompts.last();
        for (const auto *item : ges.getGameEventList()) {
            if (item->getGameEvent().HasExtension(Event_PromptRequest::ext)) {
                const auto &candidate = item->getGameEvent().GetExtension(Event_PromptRequest::ext);
                if (candidate.prompt().options_size() > 0) {
                    found = candidate;
                }
            }
        }
        return found;
    }

    static QList<Event_GameLogNotice> noticesOf(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
    {
        QList<Event_GameLogNotice> out;
        for (const auto *item : ges.getGameEventList()) {
            if (item->getGameEvent().HasExtension(Event_GameLogNotice::ext)) {
                const auto &n = item->getGameEvent().GetExtension(Event_GameLogNotice::ext);
                if (n.notice_type() == type) {
                    out.append(n);
                }
            }
        }
        return out;
    }

    static QString refusalText(const GameEventStorage &ges)
    {
        QStringList out;
        for (const auto &n : noticesOf(ges, Event_GameLogNotice::RESOLVE_REFUSED)) {
            out.append(QString::fromStdString(n.reason()));
        }
        return out.join(QLatin1String("; "));
    }
};

/// The player who is asked @p spec, by seat.
int seatOf(const Server_Player *const *players, int responderId)
{
    for (int i = 0; i < 3; ++i) {
        if (players[i]->getPlayerId() == responderId) {
            return i;
        }
    }
    return -1;
}

// Each drawer is asked its "may draw" and then its "how many" before the next drawer is asked anything.
TEST_F(DrawBodyTest, EachDrawerIsAskedMayThenHowManyBeforeTheNextDrawer)
{
    startGame();
    Server_Card *spell = put(players[0], "Test May Upto", ZoneNames::STACK);
    int hand[3];
    for (int i = 0; i < 3; ++i) {
        hand[i] = size(players[i], ZoneNames::HAND);
    }
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalText(ges).toStdString();
    // Seat, kind of every question in the order asked; the answer to a "may draw" is yes, to a "how many" is 2 / 1 / 0.
    const QList<std::pair<int, PromptSpec::Kind>> expected = {{0, PromptSpec::Confirm}, {0, PromptSpec::PickMode},
                                                              {1, PromptSpec::Confirm}, {1, PromptSpec::PickMode},
                                                              {2, PromptSpec::Confirm}, {2, PromptSpec::PickMode}};
    int asked = 0;
    while (const PendingResolve *prompt = game->getPendingResolve()) {
        ASSERT_LT(asked, expected.size());
        const int seat = seatOf(players, prompt->spec.responderId);
        EXPECT_EQ(seat, expected[asked].first) << "question " << asked;
        EXPECT_EQ(prompt->spec.kind, expected[asked].second) << "question " << asked;
        ASSERT_GE(seat, 0);
        Command_PromptResponse answer;
        answer.set_prompt_id(prompt->promptId);
        answer.add_option(prompt->spec.kind == PromptSpec::Confirm ? 0 : 2 - seat); // yes; then draw 2, 1 or 0 cards
        GameEventStorage answerEvents;
        ASSERT_EQ(players[seat]->cmdPromptResponse(answer, rc, answerEvents), Response::RespOk);
        answerEvents.sendToGame(game);
        ++asked;
    }
    EXPECT_EQ(asked, 6);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), hand[0] + 2);
    EXPECT_EQ(size(players[1], ZoneNames::HAND), hand[1] + 1);
    EXPECT_EQ(size(players[2], ZoneNames::HAND), hand[2]) << "picked none";
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    for (int i = 0; i < 3; ++i) {
        EXPECT_EQ(size(players[i], ZoneNames::HAND), hand[i]);
    }
}

// A RememberDrawn$ draw keeps develop's order: every drawer's "may draw" first, then every "how many".
TEST_F(DrawBodyTest, RememberedDrawAsksEveryMayThenEveryHowMany)
{
    startGame();
    Server_Card *spell = put(players[0], "Test May Upto Remember", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalText(ges).toStdString();
    const QList<std::pair<int, PromptSpec::Kind>> expected = {{0, PromptSpec::Confirm},  {1, PromptSpec::Confirm},
                                                              {2, PromptSpec::Confirm},  {0, PromptSpec::PickMode},
                                                              {1, PromptSpec::PickMode}, {2, PromptSpec::PickMode}};
    int asked = 0;
    while (const PendingResolve *prompt = game->getPendingResolve()) {
        ASSERT_LT(asked, expected.size());
        const int seat = seatOf(players, prompt->spec.responderId);
        EXPECT_EQ(seat, expected[asked].first) << "question " << asked;
        EXPECT_EQ(prompt->spec.kind, expected[asked].second) << "question " << asked;
        ASSERT_GE(seat, 0);
        Command_PromptResponse answer;
        answer.set_prompt_id(prompt->promptId);
        answer.add_option(prompt->spec.kind == PromptSpec::Confirm ? 0 : 1);
        GameEventStorage answerEvents;
        ASSERT_EQ(players[seat]->cmdPromptResponse(answer, rc, answerEvents), Response::RespOk);
        answerEvents.sendToGame(game);
        ++asked;
    }
    EXPECT_EQ(asked, 6);
}

// A body's RememberDrawn$ Draw that draws nothing (empty libraries) still leaves a known, empty remembered set.
TEST_F(DrawBodyTest, BodyDrawOfEmptyLibrariesStillRemembersAnEmptySet)
{
    startGame();
    put(players[0], "Test Remember Body");
    put(players[1], "Test Conundrum"); // an empty library: its draw is prevented, so the body draws 0
    put(players[2], "Test Conundrum");
    Server_Card *spell = put(players[0], "Test One Draw", ZoneNames::STACK);
    leaveInLibrary(players[1], 0);
    leaveInLibrary(players[2], 0);
    const int life0 = players[0]->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalText(ges).toStdString();
    EXPECT_EQ(players[0]->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount(), life0 + 1);
}

// A later Draw link counts the cards an earlier link's replacement bodies took: the holder's two one-card draws are
// each replaced by "each opponent draws", and the second pass sees the card the first took off the opponent's
// one-card library, so that opponent's empty-library skip applies to it instead of a draw from an empty library.
TEST_F(DrawBodyTest, LaterDrawLinkSeesWhatAnEarlierLinksBodyTook)
{
    startGame();
    put(players[0], "Test Opponents");
    put(players[1], "Test Conundrum");
    Server_Card *spell = put(players[0], "Test Two Draws", ZoneNames::STACK);
    leaveInLibrary(players[1], 1);
    const int hand0 = size(players[0], ZoneNames::HAND);
    const int hand1 = size(players[1], ZoneNames::HAND);
    const int hand2 = size(players[2], ZoneNames::HAND);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalText(ges).toStdString();
    EXPECT_EQ(size(players[0], ZoneNames::HAND), hand0);
    EXPECT_EQ(size(players[1], ZoneNames::HAND), hand1 + 1);
    EXPECT_EQ(size(players[1], ZoneNames::DECK), 0);
    EXPECT_EQ(size(players[2], ZoneNames::HAND), hand2 + 2);
    EXPECT_EQ(noticesOf(ges, Event_GameLogNotice::EMPTY_LIBRARY_DRAW).size(), 0);
    EXPECT_TRUE(game->getGameStarted());

    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(size(players[1], ZoneNames::HAND), hand1);
    EXPECT_EQ(size(players[2], ZoneNames::HAND), hand2);
}

// #4441: a body that uses no library leaves a later RememberDrawn draw alone.
TEST_F(DrawBodyTest, BodyWithoutALibraryAllowsALaterRememberedDraw)
{
    startGame();
    put(players[0], "Test Gain Body");
    Server_Card *spell = put(players[0], "Test Body Then Opp", ZoneNames::STACK);
    const int hands[3] = {size(players[0], ZoneNames::HAND), size(players[1], ZoneNames::HAND),
                          size(players[2], ZoneNames::HAND)};
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalText(ges).toStdString();
    EXPECT_EQ(size(players[0], ZoneNames::HAND), hands[0]);
    EXPECT_EQ(size(players[1], ZoneNames::HAND), hands[1] + 1);
    EXPECT_EQ(size(players[2], ZoneNames::HAND), hands[2] + 1);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    for (int seat = 0; seat < 3; ++seat) {
        EXPECT_EQ(size(players[seat], ZoneNames::HAND), hands[seat]) << seat;
    }
}

// The body draws from the libraries the next link remembers cards of: their tops aren't known, so it is refused.
TEST_F(DrawBodyTest, BodyBlocksALaterRememberedDrawOfTheLibraryItUsed)
{
    startGame();
    put(players[0], "Test Opponents");
    Server_Card *spell = put(players[0], "Test Body Then Opp", ZoneNames::STACK);
    const int hand1 = size(players[1], ZoneNames::HAND);
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(size(players[1], ZoneNames::HAND), hand1);
}

// A body's Draw with RememberDrawn$ remembers the cards it draws: the next body link counts them.
TEST_F(DrawBodyTest, BodyDrawRemembersWhatItDraws)
{
    startGame();
    put(players[0], "Test Remember Body");
    Server_Card *spell = put(players[0], "Test One Draw", ZoneNames::STACK);
    const int hand1 = size(players[1], ZoneNames::HAND);
    const int hand2 = size(players[2], ZoneNames::HAND);
    const int life0 = players[0]->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalText(ges).toStdString();
    EXPECT_EQ(size(players[1], ZoneNames::HAND), hand1 + 1);
    EXPECT_EQ(size(players[2], ZoneNames::HAND), hand2 + 1);
    EXPECT_EQ(players[0]->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount(), life0 + 3);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(size(players[1], ZoneNames::HAND), hand1);
    EXPECT_EQ(size(players[2], ZoneNames::HAND), hand2);
    EXPECT_EQ(players[0]->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount(), life0);
}

// The first drawer's replacement question comes before the second drawer's own questions.
TEST_F(DrawBodyTest, ReplacementQuestionComesBeforeTheNextDrawersQuestions)
{
    startGame();
    put(players[0], "Test Familiar");
    Server_Card *spell = put(players[0], "Test May Upto Two", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalText(ges).toStdString();
    int lastSeat = 0;
    int asked = 0;
    while (const PendingResolve *prompt = game->getPendingResolve()) {
        ASSERT_LT(asked, 20);
        const int seat = seatOf(players, prompt->spec.responderId);
        ASSERT_GE(seat, 0);
        EXPECT_GE(seat, lastSeat) << "question " << asked << " went back to an earlier drawer";
        lastSeat = seat;
        Command_PromptResponse answer;
        answer.set_prompt_id(prompt->promptId);
        answer.add_option(0);
        GameEventStorage answerEvents;
        ASSERT_EQ(players[seat]->cmdPromptResponse(answer, rc, answerEvents), Response::RespOk);
        answerEvents.sendToGame(game);
        ++asked;
    }
    EXPECT_GE(asked, 3);
    EXPECT_GE(lastSeat, 1);
}

// A body's Draw that asks "may draw" and "how many" is the Draw handler's (it remembers what it drew), so the
// holder is asked both questions and draws what it picks; one undo takes the cards back.
TEST_F(DrawBodyTest, BodyDrawWithOptionalDeciderAndUptoAsksTheHolder)
{
    startGame();
    put(players[0], "Test Body May Upto");
    Server_Card *spell = put(players[0], "Test One Draw", ZoneNames::STACK);
    const int hand = size(players[0], ZoneNames::HAND);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalText(ges).toStdString();
    int asked = 0;
    while (const PendingResolve *prompt = game->getPendingResolve()) {
        ASSERT_LT(asked, 4);
        const int seat = seatOf(players, prompt->spec.responderId);
        ASSERT_EQ(seat, 0);
        EXPECT_EQ(prompt->spec.kind, asked == 0 ? PromptSpec::Confirm : PromptSpec::PickMode);
        Command_PromptResponse answer;
        answer.set_prompt_id(prompt->promptId);
        answer.add_option(prompt->spec.kind == PromptSpec::Confirm ? 0 : 1);
        GameEventStorage answerEvents;
        ASSERT_EQ(players[seat]->cmdPromptResponse(answer, rc, answerEvents), Response::RespOk);
        answerEvents.sendToGame(game);
        ++asked;
    }
    EXPECT_EQ(asked, 2);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), hand + 1);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), hand);
}

// A body's "each opponent of the remembered owner" draw is not a form the body reader supports: the resolve is
// refused and nobody draws (the handler's abstainer exclusion is for top-level draws only).
TEST_F(DrawBodyTest, BodyDrawOfOppNonRememberedOwnerStaysRefused)
{
    startGame();
    put(players[0], "Test Body Abstain");
    Server_Card *spell = put(players[0], "Test One Draw", ZoneNames::STACK);
    const int hand0 = size(players[0], ZoneNames::HAND);
    const int hand1 = size(players[1], ZoneNames::HAND);
    const int hand2 = size(players[2], ZoneNames::HAND);
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), hand0);
    EXPECT_EQ(size(players[1], ZoneNames::HAND), hand1);
    EXPECT_EQ(size(players[2], ZoneNames::HAND), hand2);
}

// A body Draw that asks "may" / "how many" / reveals but does not remember what it drew is not a form the body reader
// supports: it is refused instead of being planned as a plain full draw.
TEST_F(DrawBodyTest, BodyDrawWithUnreadKeysAndNoRememberDrawnIsRefused)
{
    for (const char *name : {"Test Body Plain Upto", "Test Body Plain Optional", "Test Body Plain Reveal"}) {
        SCOPED_TRACE(name);
        delete game;
        game = nullptr;
        startGame();
        put(players[0], name);
        Server_Card *spell = put(players[0], "Test One Draw", ZoneNames::STACK);
        const int hand0 = size(players[0], ZoneNames::HAND);
        const int hand1 = size(players[1], ZoneNames::HAND);
        GameEventStorage ges;
        EXPECT_NE(resolve(players[0], spell, ges), Response::RespOk);
        EXPECT_EQ(size(players[0], ZoneNames::HAND), hand0);
        EXPECT_EQ(size(players[1], ZoneNames::HAND), hand1);
    }
}

// A body RememberDrawn Draw remembers the cards below the ones an earlier body Mill took off the same library.
TEST_F(DrawBodyTest, BodyRememberDrawnSkipsWhatAnEarlierBodyMillTook)
{
    startGame();
    put(players[0], "Test Body Mill Draw");
    for (int seat : {1, 2}) {
        leaveInLibrary(players[seat], 0);
        put(players[seat], "Forest", ZoneNames::DECK);
        put(players[seat], "Test Bear", ZoneNames::DECK); // top: Bear, then Forest
    }
    Server_Card *spell = put(players[0], "Test One Draw", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalText(ges).toStdString();
    for (int seat : {1, 2}) {
        SCOPED_TRACE(seat);
        const QList<Server_Card *> table = zone(players[seat], ZoneNames::TABLE)->getCards();
        ASSERT_EQ(table.size(), 1);
        EXPECT_EQ(table.first()->getName(), QString("Forest"));
        const QList<Server_Card *> yard = zone(players[seat], ZoneNames::GRAVE)->getCards();
        ASSERT_EQ(yard.size(), 1);
        EXPECT_EQ(yard.first()->getName(), QString("Test Bear"));
    }
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    for (int seat : {1, 2}) {
        EXPECT_EQ(size(players[seat], ZoneNames::TABLE), 0);
        EXPECT_EQ(size(players[seat], ZoneNames::GRAVE), 0);
    }
}

} // namespace
