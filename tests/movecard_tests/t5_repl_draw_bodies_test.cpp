/** @file t5_repl_draw_bodies_test.cpp
 *  @brief t5b-repl-draw-bodies: Draw run-chain bodies (prevent, counters, tokens, zone moves, dig) and the
 *         `Defined$` player words a replacement body names. Uses made-up scripts only.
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
    {"cantrip", "Name:Test Cantrip\nManaCost:U\nTypes:Sorcery\nA:SP$ Draw | Defined$ You | NumCards$ 1\n"},
    // Living Conundrum's shape: once the library is empty, the draw is skipped instead.
    {"conundrum", "Name:Test Conundrum\nManaCost:3 U\nTypes:Creature Spirit\nPT:5/5\n"
                  "R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | IsPresent$ Card.YouOwn | "
                  "PresentZone$ Library | PresentCompare$ EQ0 | Prevent$ True\n"},
    // Possessed Portal's shape: every player's draw is skipped.
    {"portal", "Name:Test Portal\nManaCost:7\nTypes:Artifact\n"
               "R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ Player | Prevent$ True\n"},
    // Ormos's shape: an empty library turns the draw into five +1/+1 counters on the holder.
    {"ormos", "Name:Test Ormos\nManaCost:4 U U\nTypes:Creature Sphinx\nPT:5/5\n"
              "R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | IsPresent$ Card.YouOwn | "
              "PresentZone$ Library | PresentCompare$ EQ0 | ReplaceWith$ AddCounters\n"
              "SVar:AddCounters:DB$ PutCounter | CounterType$ P1P1 | CounterNum$ 5 | Defined$ Self\n"},
    // Pursuit of Knowledge's shape: may put a study counter on the holder instead.
    {"pursuit", "Name:Test Pursuit\nManaCost:3 W\nTypes:Enchantment\n"
                "R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | Optional$ True | ReplaceWith$ Counter\n"
                "SVar:Counter:DB$ PutCounter | Defined$ Self | CounterNum$ 1 | CounterType$ STUDY\n"},
    // Hullbreacher's shape: an opponent's draw makes a Treasure for the holder.
    {"hullbreacher", "Name:Test Hullbreacher\nManaCost:2 U\nTypes:Creature Merfolk Pirate\nPT:3/2\n"
                     "R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ Opponent | "
                     "NotFirstCardInDrawStep$ True | ReplaceWith$ RepTreasure\n"
                     "SVar:RepTreasure:DB$ Token | TokenScript$ c_a_treasure_sac\n"},
    // Asmodeus's shape: the draw exiles the top card face down instead.
    {"asmodeus", "Name:Test Asmodeus\nManaCost:4 B B\nTypes:Legendary Creature Devil God\nPT:6/6\n"
                 "R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ ExileTop\n"
                 "SVar:ExileTop:DB$ ChangeZone | Defined$ TopOfLibrary | Origin$ Library | Destination$ Exile | "
                 "ExileFaceDown$ True\n"},
    // Uba Mask's shape: any player's draw exiles that card face up instead.
    {"ubamask", "Name:Test Uba Mask\nManaCost:4\nTypes:Artifact\n"
                "R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ Player | ReplaceWith$ ExileTop\n"
                "SVar:ExileTop:DB$ Dig | Defined$ ReplacedPlayer | DigNum$ 1 | ChangeNum$ All | "
                "DestinationZone$ Exile | NoReveal$ True\n"},
    // Defined$ beyond You/ReplacedPlayer: every player draws instead.
    {"everyone", "Name:Test Everyone\nManaCost:2 U\nTypes:Enchantment\n"
                 "R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ EachDraws\n"
                 "SVar:EachDraws:DB$ Draw | Defined$ Player | NumCards$ 1\n"},
    // Each opponent draws instead.
    {"opponents", "Name:Test Opponents\nManaCost:1 U\nTypes:Enchantment\n"
                  "R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ OppDraws\n"
                  "SVar:OppDraws:DB$ Draw | Defined$ Opponent | NumCards$ 1\n"},
    // #2054: Notion Thief's shape: an opponent's draw is skipped and the holder draws instead.
    {"thief", "Name:Test Thief\nManaCost:2 U B\nTypes:Creature Human Rogue\nPT:3/1\n"
              "R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ Opponent | ReplaceWith$ RepYouDraw | "
              "NotFirstCardInDrawStep$ True\n"
              "SVar:RepYouDraw:DB$ Draw | Defined$ You | NumCards$ 1\n"},
    // #2054: Thought Reflection's shape: the holder draws two instead.
    {"reflection", "Name:Test Reflection\nManaCost:4 U U U\nTypes:Enchantment\n"
                   "R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ DrawTwo\n"
                   "SVar:DrawTwo:DB$ Draw | Defined$ You | NumCards$ 2\n"},
    // #2054: Laboratory Maniac's shape: drawing from an empty library wins instead.
    {"maniac", "Name:Test Maniac\nManaCost:2 U\nTypes:Creature Human Wizard\nPT:2/2\n"
               "R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | IsPresent$ Card.YouOwn | "
               "PresentZone$ Library | PresentCompare$ EQ0 | ReplaceWith$ Win\n"
               "SVar:Win:DB$ WinsGame | Defined$ You\n"},
    {"divination", "Name:Test Divination\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Draw | Defined$ You | NumCards$ 2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Cantrip", "Test Conundrum", "Test Portal", "Test Ormos", "Test Pursuit",
                             "Test Hullbreacher", "Test Asmodeus", "Test Uba Mask", "Test Everyone", "Test Opponents",
                             "Test Thief", "Test Reflection", "Test Maniac", "Test Divination"}) {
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

TEST_F(DrawBodyTest, PreventSkipsTheDrawOnceTheLibraryIsEmpty)
{
    startGame();
    leaveInLibrary(players[0], 0);
    put(players[0], "Test Conundrum");
    Server_Card *spell = put(players[0], "Test Cantrip", ZoneNames::STACK);
    const int handBefore = size(players[0], ZoneNames::HAND);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), handBefore);
    EXPECT_EQ(noticesOf(ges, Event_GameLogNotice::EMPTY_LIBRARY_DRAW).size(), 0);
    EXPECT_TRUE(game->getGameStarted());

    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), handBefore);
}

TEST_F(DrawBodyTest, PreventSkipsAnotherPlayersDraw)
{
    startGame();
    put(players[0], "Test Portal");
    Server_Card *spell = put(players[1], "Test Cantrip", ZoneNames::STACK);
    const int handBefore = size(players[1], ZoneNames::HAND);
    const int deckBefore = size(players[1], ZoneNames::DECK);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[1], spell, ges), Response::RespOk);
    EXPECT_EQ(size(players[1], ZoneNames::HAND), handBefore);
    EXPECT_EQ(size(players[1], ZoneNames::DECK), deckBefore);
}

TEST_F(DrawBodyTest, PutCounterBodyPutsCountersOnTheHolderAndUndoes)
{
    startGame();
    leaveInLibrary(players[0], 0);
    Server_Card *ormos = put(players[0], "Test Ormos");
    Server_Card *spell = put(players[0], "Test Cantrip", ZoneNames::STACK);
    const int handBefore = size(players[0], ZoneNames::HAND);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), handBefore);
    EXPECT_EQ(ormos->getCounter(ormos->counterIdForType(QStringLiteral("+1/+1"))), 5);

    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(ormos->getCounter(ormos->counterIdForType(QStringLiteral("+1/+1"))), 0);
}

TEST_F(DrawBodyTest, OptionalPutCounterAsksAndApplies)
{
    startGame();
    Server_Card *pursuit = put(players[0], "Test Pursuit");
    Server_Card *spell = put(players[0], "Test Cantrip", ZoneNames::STACK);
    const int handBefore = size(players[0], ZoneNames::HAND);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest may = lastPrompt(ges);
    ASSERT_TRUE(may.has_prompt());
    Command_PromptResponse yes;
    yes.set_prompt_id(may.prompt().prompt_id());
    yes.add_option(0);
    GameEventStorage done;
    ASSERT_EQ(players[0]->cmdPromptResponse(yes, rc, done), Response::RespOk);

    EXPECT_EQ(size(players[0], ZoneNames::HAND), handBefore);
    EXPECT_EQ(pursuit->getCounter(pursuit->counterIdForType(QStringLiteral("STUDY"))), 1);
}

TEST_F(DrawBodyTest, OptionalPutCounterDeclinedDrawsNormally)
{
    startGame();
    put(players[0], "Test Pursuit");
    Server_Card *spell = put(players[0], "Test Cantrip", ZoneNames::STACK);
    const int handBefore = size(players[0], ZoneNames::HAND);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest may = lastPrompt(ges);
    ASSERT_TRUE(may.has_prompt());
    Command_PromptResponse no;
    no.set_prompt_id(may.prompt().prompt_id());
    no.add_option(1);
    GameEventStorage done;
    ASSERT_EQ(players[0]->cmdPromptResponse(no, rc, done), Response::RespOk);

    EXPECT_EQ(size(players[0], ZoneNames::HAND), handBefore + 1);
}

TEST_F(DrawBodyTest, OpponentDrawMakesATreasureForTheHolder)
{
    startGame();
    put(players[0], "Test Hullbreacher");
    put(players[1], "Test Bear"); // a permanent, so the draw is not the first of the draw step
    Server_Card *spell = put(players[1], "Test Cantrip", ZoneNames::STACK);
    const int handBefore = size(players[1], ZoneNames::HAND);
    const int tableBefore = size(players[0], ZoneNames::TABLE);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[1], spell, ges), Response::RespOk);
    EXPECT_EQ(size(players[1], ZoneNames::HAND), handBefore);
    EXPECT_EQ(size(players[0], ZoneNames::TABLE), tableBefore + 1);

    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[1], undone), Response::RespOk);
    EXPECT_EQ(size(players[0], ZoneNames::TABLE), tableBefore);
}

TEST_F(DrawBodyTest, ChangeZoneBodyExilesTheTopCardFaceDownAndUndoes)
{
    startGame();
    put(players[0], "Test Asmodeus");
    Server_Card *spell = put(players[0], "Test Cantrip", ZoneNames::STACK);
    const int deckBefore = size(players[0], ZoneNames::DECK);
    const int exileBefore = size(players[0], ZoneNames::EXILE);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(size(players[0], ZoneNames::DECK), deckBefore - 1);
    ASSERT_EQ(size(players[0], ZoneNames::EXILE), exileBefore + 1);
    EXPECT_TRUE(zone(players[0], ZoneNames::EXILE)->getCards().last()->getFaceDown());

    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(size(players[0], ZoneNames::DECK), deckBefore);
    EXPECT_EQ(size(players[0], ZoneNames::EXILE), exileBefore);
}

TEST_F(DrawBodyTest, DigBodyExilesTheTopCardAndUndoes)
{
    startGame();
    put(players[0], "Test Uba Mask");
    Server_Card *spell = put(players[0], "Test Cantrip", ZoneNames::STACK);
    const int deckBefore = size(players[0], ZoneNames::DECK);
    const int exileBefore = size(players[0], ZoneNames::EXILE);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalText(ges).toStdString();
    EXPECT_EQ(size(players[0], ZoneNames::DECK), deckBefore - 1);
    EXPECT_EQ(size(players[0], ZoneNames::EXILE), exileBefore + 1);

    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(size(players[0], ZoneNames::DECK), deckBefore);
    EXPECT_EQ(size(players[0], ZoneNames::EXILE), exileBefore);
}

TEST_F(DrawBodyTest, DefinedPlayerDrawsForEveryPlayer)
{
    startGame();
    put(players[0], "Test Everyone");
    Server_Card *spell = put(players[0], "Test Cantrip", ZoneNames::STACK);
    const int hand0 = size(players[0], ZoneNames::HAND);
    const int hand1 = size(players[1], ZoneNames::HAND);
    const int hand2 = size(players[2], ZoneNames::HAND);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), hand0 + 1);
    EXPECT_EQ(size(players[1], ZoneNames::HAND), hand1 + 1);
    EXPECT_EQ(size(players[2], ZoneNames::HAND), hand2 + 1);

    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), hand0);
    EXPECT_EQ(size(players[1], ZoneNames::HAND), hand1);
    EXPECT_EQ(size(players[2], ZoneNames::HAND), hand2);
}

TEST_F(DrawBodyTest, DefinedOpponentDrawsForTheOpponents)
{
    startGame();
    put(players[0], "Test Opponents");
    Server_Card *spell = put(players[0], "Test Cantrip", ZoneNames::STACK);
    const int hand0 = size(players[0], ZoneNames::HAND);
    const int hand1 = size(players[1], ZoneNames::HAND);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), hand0);
    EXPECT_EQ(size(players[1], ZoneNames::HAND), hand1 + 1);

    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(size(players[1], ZoneNames::HAND), hand1);
}

// #2054: a chain's Draw link is a new draw, so the replacements of whoever draws apply to it. Here each opponent's
// draw is replaced by the holder's Notion Thief shape, so the holder draws both cards instead.
TEST_F(DrawBodyTest, ChainDrawForAnOpponentGoesThroughTheirDrawReplacement)
{
    startGame();
    put(players[0], "Test Opponents");
    put(players[0], "Test Thief");
    Server_Card *spell = put(players[0], "Test Cantrip", ZoneNames::STACK);
    const int hand0 = size(players[0], ZoneNames::HAND);
    const int hand1 = size(players[1], ZoneNames::HAND);
    const int hand2 = size(players[2], ZoneNames::HAND);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalText(ges).toStdString();
    EXPECT_EQ(size(players[0], ZoneNames::HAND), hand0 + 2);
    EXPECT_EQ(size(players[1], ZoneNames::HAND), hand1);
    EXPECT_EQ(size(players[2], ZoneNames::HAND), hand2);

    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), hand0);
    EXPECT_EQ(size(players[1], ZoneNames::HAND), hand1);
    EXPECT_EQ(size(players[2], ZoneNames::HAND), hand2);
}

// #2054: the line a chain came from is used up for its own Draw links (CR 614.5), so the holder's own draw is an
// ordinary one, while the holder's Notion Thief shape still replaces each opponent's draw.
TEST_F(DrawBodyTest, ChainDrawSkipsItsOwnLineButNotAnotherReplacement)
{
    startGame();
    put(players[0], "Test Everyone");
    put(players[0], "Test Thief");
    Server_Card *spell = put(players[0], "Test Cantrip", ZoneNames::STACK);
    const int hand0 = size(players[0], ZoneNames::HAND);
    const int hand1 = size(players[1], ZoneNames::HAND);
    const int hand2 = size(players[2], ZoneNames::HAND);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalText(ges).toStdString();
    EXPECT_EQ(size(players[0], ZoneNames::HAND), hand0 + 3);
    EXPECT_EQ(size(players[1], ZoneNames::HAND), hand1);
    EXPECT_EQ(size(players[2], ZoneNames::HAND), hand2);

    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), hand0);
}

// #2054: a two-card draw runs the body twice. The second run's Draw link sees the card the first one took, so the
// opponent's empty-library skip (Living Conundrum's shape) applies to it instead of a draw from an empty library.
TEST_F(DrawBodyTest, SecondBodyRunSeesTheFirstRunsDraw)
{
    startGame();
    put(players[0], "Test Opponents");
    put(players[1], "Test Conundrum");
    Server_Card *spell = put(players[0], "Test Divination", ZoneNames::STACK);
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
    EXPECT_EQ(size(players[1], ZoneNames::DECK), 1);
    EXPECT_EQ(size(players[2], ZoneNames::HAND), hand2);
}

// #2054: a replacement of the chain's draw that runs its own body is not planned inside the chain: the whole draw stays
// manual and nothing changes.
TEST_F(DrawBodyTest, ChainDrawReplacedByAnotherBodyRefuses)
{
    startGame();
    put(players[0], "Test Opponents");
    put(players[0], "Test Hullbreacher");
    Server_Card *spell = put(players[0], "Test Cantrip", ZoneNames::STACK);
    const int hand0 = size(players[0], ZoneNames::HAND);
    const int hand1 = size(players[1], ZoneNames::HAND);
    const int table0 = size(players[0], ZoneNames::TABLE);

    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), hand0);
    EXPECT_EQ(size(players[1], ZoneNames::HAND), hand1);
    EXPECT_EQ(size(players[0], ZoneNames::TABLE), table0);
    EXPECT_NE(refusalText(ges).indexOf(QLatin1String("Test Hullbreacher")), -1) << refusalText(ges).toStdString();
}

// #2054, CR 616.1: a skip that waits for the empty library beside an amount line leaves the order to the player.
TEST_F(DrawBodyTest, DeferredPreventBesideAnAmountLineRefuses)
{
    startGame();
    put(players[0], "Test Conundrum");
    put(players[0], "Test Reflection");
    Server_Card *spell = put(players[0], "Test Cantrip", ZoneNames::STACK);
    leaveInLibrary(players[0], 1);
    const int handBefore = size(players[0], ZoneNames::HAND);

    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), handBefore);
    EXPECT_EQ(size(players[0], ZoneNames::DECK), 1);
    EXPECT_NE(refusalText(ges).indexOf(QLatin1String("Test Conundrum")), -1) << refusalText(ges).toStdString();
}

// #2054, CR 616.1: the same skip beside an empty-library line (Laboratory Maniac) leaves the order to the player.
TEST_F(DrawBodyTest, DeferredPreventBesideAnEmptyLibraryLineRefuses)
{
    startGame();
    put(players[0], "Test Conundrum");
    put(players[0], "Test Maniac");
    Server_Card *spell = put(players[0], "Test Divination", ZoneNames::STACK);
    leaveInLibrary(players[0], 1);
    const int handBefore = size(players[0], ZoneNames::HAND);

    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), handBefore);
    EXPECT_EQ(size(players[0], ZoneNames::DECK), 1);
    EXPECT_TRUE(game->getGameStarted());
    EXPECT_NE(refusalText(ges).indexOf(QLatin1String("Test Conundrum")), -1) << refusalText(ges).toStdString();
}

} // namespace
