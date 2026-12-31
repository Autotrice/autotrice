/** @file draw_replace_test.cpp
 *  @brief F2-8: Draw replacements for every server-made draw and Dredge refusal.
 *         Uses made-up scripts only.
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
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_designation.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/event_reveal_cards.pb.h>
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
    {"drawthree", "Name:Test Draw Three\nManaCost:3 U\nTypes:Sorcery\nA:SP$ Draw | Defined$ You | NumCards$ 3\n"},
    {"cantrip", "Name:Test Cantrip\nManaCost:U\nTypes:Sorcery\nA:SP$ Draw | Defined$ You | NumCards$ 1\n"},
    {"reflection", "Name:Test Reflection\nManaCost:4 U U U\nTypes:Enchantment\n"
                   "R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ DrawTwo\n"
                   "SVar:DrawTwo:DB$ Draw | Defined$ You | NumCards$ 2\n"},
    {"spock", "Name:Test Scholar\nManaCost:2 U U\nTypes:Creature Human\nPT:2/4\n"
              "R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ DrawTwo\n"
              "SVar:DrawTwo:DB$ Draw | Defined$ You | NumCards$ 2\n"},
    {"insight", "Name:Test Insight\nManaCost:2 U U\nTypes:Enchantment\n"
                "R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | NotFirstCardInDrawStep$ True | "
                "ReplaceWith$ DrawTwo\n"
                "SVar:DrawTwo:DB$ Draw | Defined$ You | NumCards$ 2\n"},
    {"firstextra", "Name:Test Firstextra\nManaCost:2 U\nTypes:Creature Human\nPT:2/2\n"
                   "R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | FirstExtraCardDrawnThisTurn$ True | "
                   "ReplaceWith$ DrawFour\n"
                   "SVar:DrawFour:DB$ Draw | Defined$ You | NumCards$ 4\n"},
    {"scrivener", "Name:Test Scrivener\nManaCost:1 B\nTypes:Creature Zombie\nPT:2/1\n"
                  "R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | Hellbent$ True | "
                  "ReplaceWith$ DrawTwo\n"
                  "SVar:DrawTwo:DB$ Draw | NumCards$ 2 | SubAbility$ DBLoseLife\n"
                  "SVar:DBLoseLife:DB$ LoseLife | Defined$ You | LifeAmount$ 1\n"},
    {"bodyline", "Name:Test Body\nManaCost:1 U\nTypes:Enchantment\n"
                 "R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ Body\n"
                 "SVar:Body:DB$ MadeUpApi | Defined$ You\n"},
    {"dredger", "Name:Test Dredger\nManaCost:2 B\nTypes:Creature Imp\nPT:1/2\nK:Dredge:5\n"},
    {"maniac", "Name:Test Maniac\nManaCost:2 U\nTypes:Creature Human Wizard\nPT:2/2\n"
               "R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | IsPresent$ Card.YouOwn | "
               "PresentZone$ Library | PresentCompare$ EQ0 | ReplaceWith$ Win\n"
               "SVar:Win:DB$ WinsGame | Defined$ You\n"},
    // #4432: Notion Thief's shape, and effects that make several players draw (Temple Bell).
    {"thief", "Name:Test Thief\nManaCost:2 U B\nTypes:Creature Human Rogue\nPT:3/1\n"
              "R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ Opponent | ReplaceWith$ RepYouDraw | "
              "NotFirstCardInDrawStep$ True\n"
              "SVar:RepYouDraw:DB$ Draw | Defined$ You | NumCards$ 1\n"},
    {"bell", "Name:Test Bell\nManaCost:3\nTypes:Sorcery\nA:SP$ Draw | Defined$ Player | NumCards$ 1\n"},
    // #4433: Underrealm Lich's shape.
    {"lich", "Name:Test Lich\nManaCost:3 B G\nTypes:Creature Zombie\nPT:4/3\n"
             "R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ DBDig\n"
             "SVar:DBDig:DB$ Dig | DigNum$ 3 | ChangeNum$ 1 | ChangeValid$ Card | DestinationZone2$ Graveyard | "
             "NoReveal$ True\n"},
    {"rembell", "Name:Test Remember Bell\nManaCost:3\nTypes:Sorcery\n"
                "A:SP$ Draw | Defined$ Opponent | NumCards$ 1 | RememberDrawn$ True | SubAbility$ DBDraw\n"
                "SVar:DBDraw:DB$ Draw | Defined$ You | NumCards$ 1\n"},
    {"learn", "Name:Test Learn\nManaCost:1 G\nTypes:Sorcery\nA:SP$ Learn\n"},
    {"lesson", "Name:Test Lesson\nManaCost:2\nTypes:Sorcery Lesson\nA:SP$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    {"cycler", "Name:Test Cycler\nManaCost:2\nTypes:Artifact\nK:Cycling:0\n"},
    {"connive", "Name:Test Connive\nManaCost:1 U\nTypes:Sorcery\n"
                "A:SP$ Connive | ValidTgts$ Creature.YouCtrl | TgtPrompt$ Select creature\n"},
    {"remdraw", "Name:Test Remember Draw\nManaCost:2 U\nTypes:Sorcery\n"
                "A:SP$ Draw | Defined$ You | NumCards$ 1 | RememberDrawn$ True | SubAbility$ DBExile\n"
                "SVar:DBExile:DB$ ChangeZone | Defined$ Remembered | Origin$ Hand | Destination$ Exile\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Cantrip", "Test Reflection", "Test Scholar", "Test Insight",
                             "Test Firstextra", "Test Scrivener", "Test Dredger", "Test Maniac", "Test Draw Three",
                             "Test Body", "Test Learn", "Test Cycler", "Test Connive", "Test Remember Draw"}) {
        deck.addCard(name, "main");
    }
    deck.addCard("Test Reflection", "main");
    deck.addCard("Test Cantrip", "main");
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    for (const char *name : {"Test Thief", "Test Bell", "Test Remember Bell", "Test Lich"}) {
        deck.addCard(name, "main");
    }
    deck.addCard("Test Lesson", "side");
    return deck.writeToString_Native().toStdString();
}

class DrawReplaceTest : public ::testing::Test
{
protected:
    static constexpr int kUpkeep = 1;
    static constexpr int kDrawStep = 2;
    static constexpr int kMain1 = 3;
    static constexpr int kEndStep = 10;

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
        game = new Server_Game(config, room);
        room->addGame(game);
        for (int i = 0; i < 2; ++i) {
            game->addPlayer(uis[i], rc, GameRoleInfo{}, false);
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
        game->setActivePhase(kMain1);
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

    static void emptyHand(Server_Player *player)
    {
        GameEventStorage ges;
        for (Server_Card *c : zone(player, ZoneNames::HAND)->getCards()) {
            CardToMove move;
            move.set_card_id(c->getId());
            ASSERT_EQ(
                player->moveCard(ges, zone(player, ZoneNames::HAND), {&move}, zone(player, ZoneNames::EXILE), 0, 0),
                Response::RespOk);
        }
        ASSERT_EQ(size(player, ZoneNames::HAND), 0);
    }

    Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        resolveFromUnder(player, cmd.card_id(), ges);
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

    static Response::ResponseCode aim(Server_Player *caster, const Server_Card *spell, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(caster->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return caster->cmdCreateArrow(cmd, rc, ges);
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
};

TEST_F(DrawReplaceTest, DoubledDrawIsNotDoubledAgain)
{
    startGame();
    put(players[0], "Test Reflection");
    Server_Card *spell = put(players[0], "Test Cantrip", ZoneNames::STACK);
    const int handBefore = size(players[0], ZoneNames::HAND);
    const int deckBefore = size(players[0], ZoneNames::DECK);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), handBefore + 2);
    EXPECT_EQ(size(players[0], ZoneNames::DECK), deckBefore - 2);

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), handBefore);
    EXPECT_EQ(size(players[0], ZoneNames::DECK), deckBefore);
}

TEST_F(DrawReplaceTest, TwoReflectionsMakeFour)
{
    startGame();
    put(players[0], "Test Reflection");
    put(players[0], "Test Scholar");
    Server_Card *spell = put(players[0], "Test Cantrip", ZoneNames::STACK);
    const int handBefore = size(players[0], ZoneNames::HAND);
    const int deckBefore = size(players[0], ZoneNames::DECK);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), handBefore + 4);
    EXPECT_EQ(size(players[0], ZoneNames::DECK), deckBefore - 4);

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), handBefore);
    EXPECT_EQ(size(players[0], ZoneNames::DECK), deckBefore);
}

TEST_F(DrawReplaceTest, ManualDrawIsLiteral)
{
    startGame();
    put(players[0], "Test Reflection");
    put(players[0], "Test Scholar");
    const int handBefore = size(players[0], ZoneNames::HAND);
    const int deckBefore = size(players[0], ZoneNames::DECK);

    Command_DrawCards cmd;
    cmd.set_number(1);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdDrawCards(cmd, rc, ges), Response::RespOk);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), handBefore + 1);
    EXPECT_EQ(size(players[0], ZoneNames::DECK), deckBefore - 1);
}

TEST_F(DrawReplaceTest, DredgeInGraveyardLeavesTheDrawManual)
{
    startGame();
    put(players[0], "Test Dredger", ZoneNames::GRAVE);
    ASSERT_GE(size(players[0], ZoneNames::DECK), 5);
    Server_Card *spell = put(players[0], "Test Cantrip", ZoneNames::STACK);
    const int handBefore = size(players[0], ZoneNames::HAND);
    const int deckBefore = size(players[0], ZoneNames::DECK);

    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), handBefore);
    EXPECT_EQ(size(players[0], ZoneNames::DECK), deckBefore);
    const auto refusals = noticesOf(ges, Event_GameLogNotice::RESOLVE_REFUSED);
    ASSERT_EQ(refusals.size(), 1);
    EXPECT_NE(QString::fromStdString(refusals[0].reason()).indexOf(QLatin1String("Test Dredger")), -1);
}

TEST_F(DrawReplaceTest, DredgeWithTooSmallLibraryIsIgnored)
{
    startGame();
    put(players[0], "Test Dredger", ZoneNames::GRAVE);
    leaveInLibrary(players[0], 4);
    Server_Card *spell = put(players[0], "Test Cantrip", ZoneNames::STACK);
    const int handBefore = size(players[0], ZoneNames::HAND);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), handBefore + 1);
    EXPECT_EQ(size(players[0], ZoneNames::DECK), 3);

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), handBefore);
    EXPECT_EQ(size(players[0], ZoneNames::DECK), 4);
}

TEST_F(DrawReplaceTest, MonarchWithThoughtReflectionDrawsTwo)
{
    startGame(true);
    {
        GameEventStorage ges;
        game->setDesignationHolder(Command_SetDesignation::MONARCH, players[0]->getPlayerId(), ges);
    }
    put(players[0], "Test Reflection");
    uis[0]->notices.clear();
    const int handBefore = size(players[0], ZoneNames::HAND);
    const int deckBefore = size(players[0], ZoneNames::DECK);

    game->setActivePhase(kEndStep);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), handBefore + 2);
    EXPECT_EQ(size(players[0], ZoneNames::DECK), deckBefore - 2);
    EXPECT_EQ(uis[0]->noticeCount(Event_GameLogNotice::MONARCH_DRAW), 1);
    EXPECT_EQ(uis[0]->noticeCount(Event_GameLogNotice::RESOLVE_REFUSED), 0);
}

// #3913: a phased-out Laboratory Maniac changes no draw, so the empty library is announced.
TEST_F(DrawReplaceTest, AnEmptyLibraryIsAnnouncedWhileTheReplacerIsPhasedOut)
{
    startGame(true);
    Server_Card *maniac = put(players[0], "Test Maniac");
    leaveInLibrary(players[0], 0);
    for (const bool phasedOut : {false, true}) {
        maniac->setPhasedOut(phasedOut);
        uis[0]->notices.clear();
        GameEventStorage ges;
        ASSERT_EQ(players[0]->drawCards(ges, 1), Response::RespOk);
        ges.sendToGame(game);
        EXPECT_EQ(uis[0]->noticeCount(Event_GameLogNotice::EMPTY_LIBRARY_DRAW), phasedOut ? 1 : 0);
    }
}

TEST_F(DrawReplaceTest, MonarchEmptyLibraryWithLaboratoryManiacIsNotALoss)
{
    startGame(true);
    {
        GameEventStorage ges;
        game->setDesignationHolder(Command_SetDesignation::MONARCH, players[0]->getPlayerId(), ges);
    }
    put(players[0], "Test Maniac");
    leaveInLibrary(players[0], 0);
    uis[0]->notices.clear();

    game->setActivePhase(kEndStep);
    EXPECT_EQ(uis[0]->noticeCount(Event_GameLogNotice::EMPTY_LIBRARY_DRAW), 0);
    EXPECT_EQ(uis[0]->noticeCount(Event_GameLogNotice::MONARCH_DRAW), 0);
    // #1577 (CY2): the Win body replaces the draw, so the monarch's draw is offered on the stack instead of refused.
    EXPECT_EQ(uis[0]->noticeCount(Event_GameLogNotice::RESOLVE_REFUSED), 0);
    EXPECT_EQ(uis[0]->noticeCount(Event_GameLogNotice::TRIGGER_OFFERED), 1);
    EXPECT_EQ(size(players[0], ZoneNames::STACK), 1);
}

TEST_F(DrawReplaceTest, LearnDrawIsReplaced)
{
    startGame();
    put(players[0], "Test Reflection");
    put(players[0], "Test Bear", ZoneNames::HAND);
    Server_Card *spell = put(players[0], "Test Learn", ZoneNames::STACK);
    const int handBefore = size(players[0], ZoneNames::HAND);
    const int deckBefore = size(players[0], ZoneNames::DECK);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest mode = lastPrompt(ges);
    ASSERT_EQ(mode.prompt().options_size(), 3); // fetch, rummage, neither
    Command_PromptResponse pickMode;
    pickMode.set_prompt_id(mode.prompt().prompt_id());
    pickMode.add_option(1); // rummage
    GameEventStorage second;
    ASSERT_EQ(players[0]->cmdPromptResponse(pickMode, rc, second), Response::RespOk);
    const Event_PromptRequest pickCard = lastPrompt(second);
    ASSERT_GT(pickCard.prompt().options_size(), 0);
    Command_PromptResponse choose;
    choose.set_prompt_id(pickCard.prompt().prompt_id());
    choose.add_option(0);
    GameEventStorage third;
    ASSERT_EQ(players[0]->cmdPromptResponse(choose, rc, third), Response::RespOk);

    // Discarded 1, drew 2 via Thought Reflection -> net +1 card in hand, -2 in deck.
    EXPECT_EQ(size(players[0], ZoneNames::HAND), handBefore + 1);
    EXPECT_EQ(size(players[0], ZoneNames::DECK), deckBefore - 2);

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), handBefore);
    EXPECT_EQ(size(players[0], ZoneNames::DECK), deckBefore);
}

TEST_F(DrawReplaceTest, LearnFetchWorksWithDredgeInGraveyard)
{
    startGame();
    put(players[0], "Test Dredger", ZoneNames::GRAVE);
    Server_Card *spell = put(players[0], "Test Learn", ZoneNames::STACK);
    const int handBefore = size(players[0], ZoneNames::HAND);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest mode = lastPrompt(ges);
    ASSERT_GE(mode.prompt().options_size(), 2);
    Command_PromptResponse pickMode;
    pickMode.set_prompt_id(mode.prompt().prompt_id());
    pickMode.add_option(0); // fetch
    GameEventStorage second;
    ASSERT_EQ(players[0]->cmdPromptResponse(pickMode, rc, second), Response::RespOk);
    const Event_PromptRequest pickCard = lastPrompt(second);
    ASSERT_EQ(pickCard.prompt().options_size(), 1);
    Command_PromptResponse choose;
    choose.set_prompt_id(pickCard.prompt().prompt_id());
    choose.add_option(0);
    GameEventStorage third;
    ASSERT_EQ(players[0]->cmdPromptResponse(choose, rc, third), Response::RespOk);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), handBefore + 1);
    bool revealed = false;
    for (const auto *item : third.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (!event.HasExtension(Event_RevealCards::ext)) {
            continue;
        }
        const auto &reveal = event.GetExtension(Event_RevealCards::ext);
        if (reveal.zone_name() != ZoneNames::SIDEBOARD) {
            continue;
        }
        for (const auto &card : reveal.cards()) {
            revealed = revealed || card.name() == "Test Lesson";
        }
    }
    EXPECT_TRUE(revealed) << "the fetched Lesson is revealed to everyone";
}

TEST_F(DrawReplaceTest, LearnDiscardingDredgeCardLeavesDrawManual)
{
    startGame();
    emptyHand(players[0]);
    put(players[0], "Test Dredger", ZoneNames::HAND);
    ASSERT_GE(size(players[0], ZoneNames::DECK), 5);
    Server_Card *spell = put(players[0], "Test Learn", ZoneNames::STACK);
    const int deckBefore = size(players[0], ZoneNames::DECK);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest mode = lastPrompt(ges);
    Command_PromptResponse pickMode;
    pickMode.set_prompt_id(mode.prompt().prompt_id());
    pickMode.add_option(1); // rummage
    GameEventStorage second;
    ASSERT_EQ(players[0]->cmdPromptResponse(pickMode, rc, second), Response::RespOk);
    const Event_PromptRequest pickCard = lastPrompt(second);
    ASSERT_EQ(pickCard.prompt().options_size(), 1);
    Command_PromptResponse choose;
    choose.set_prompt_id(pickCard.prompt().prompt_id());
    choose.add_option(0);
    GameEventStorage third;
    ASSERT_EQ(players[0]->cmdPromptResponse(choose, rc, third), Response::RespOk);

    // Discarded Test Dredger to graveyard, then refused the draw so library stayed intact.
    EXPECT_EQ(size(players[0], ZoneNames::GRAVE), 2); // Test Learn + Test Dredger
    EXPECT_EQ(size(players[0], ZoneNames::HAND), 0);
    EXPECT_EQ(size(players[0], ZoneNames::DECK), deckBefore);
    const auto partial = noticesOf(third, Event_GameLogNotice::CARD_PARTIALLY_RESOLVED);
    ASSERT_EQ(partial.size(), 1);
    EXPECT_NE(QString::fromStdString(partial[0].reason()).indexOf(QLatin1String("Test Dredger")), -1);
}

TEST_F(DrawReplaceTest, ConniveWithOwnReflectionRefusesWhenLibraryHasMultipleCards)
{
    startGame();
    put(players[0], "Test Reflection");
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *spell = put(players[0], "Test Connive", ZoneNames::STACK);
    ASSERT_EQ(aim(players[0], spell, bear), Response::RespOk);
    const int deckBefore = size(players[0], ZoneNames::DECK);

    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(size(players[0], ZoneNames::DECK), deckBefore);
}

TEST_F(DrawReplaceTest, CyclingDrawIsReplaced)
{
    startGame();
    put(players[0], "Test Reflection");
    Server_Card *cycler = put(players[0], "Test Cycler", ZoneNames::HAND);
    const int handBefore = size(players[0], ZoneNames::HAND);
    const int deckBefore = size(players[0], ZoneNames::DECK);

    Command_ActivateAbility cmd;
    cmd.set_zone(ZoneNames::HAND);
    cmd.set_card_id(cycler->getId());
    cmd.set_cycle(true);
    cmd.set_pay_cost(true);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdActivateAbility(cmd, rc, ges), Response::RespOk);

    // Discarded 1 cycler, drew 2 cards -> net +1 card in hand, -2 in deck.
    EXPECT_EQ(size(players[0], ZoneNames::HAND), handBefore + 1);
    EXPECT_EQ(size(players[0], ZoneNames::DECK), deckBefore - 2);
    const auto cycled = noticesOf(ges, Event_GameLogNotice::CYCLED);
    ASSERT_EQ(cycled.size(), 1);
    EXPECT_EQ(cycled[0].value(), 2);
}

TEST_F(DrawReplaceTest, CyclingWithDredgeLeavesTheDrawManual)
{
    startGame();
    put(players[0], "Test Dredger", ZoneNames::GRAVE);
    ASSERT_GE(size(players[0], ZoneNames::DECK), 5);
    Server_Card *cycler = put(players[0], "Test Cycler", ZoneNames::HAND);
    const int handBefore = size(players[0], ZoneNames::HAND);
    const int deckBefore = size(players[0], ZoneNames::DECK);

    Command_ActivateAbility cmd;
    cmd.set_zone(ZoneNames::HAND);
    cmd.set_card_id(cycler->getId());
    cmd.set_cycle(true);
    cmd.set_pay_cost(true);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdActivateAbility(cmd, rc, ges), Response::RespOk);

    // Discarded 1 cycler, draw stayed manual -> 0 drawn.
    EXPECT_EQ(size(players[0], ZoneNames::HAND), handBefore - 1);
    EXPECT_EQ(size(players[0], ZoneNames::DECK), deckBefore);
    const auto cycled = noticesOf(ges, Event_GameLogNotice::CYCLED);
    ASSERT_EQ(cycled.size(), 1);
    EXPECT_EQ(cycled[0].value(), 0);
    EXPECT_NE(QString::fromStdString(cycled[0].reason()).indexOf(QLatin1String("Test Dredger")), -1);
}

// C1-4: every caller still passes DrawBodies::Refuse, so a `ReplaceWith$ <DB$>` body leaves the draw manual.
TEST_F(DrawReplaceTest, BodyLineStillRefusesADrawEffect)
{
    startGame();
    put(players[0], "Test Body");
    Server_Card *spell = put(players[0], "Test Cantrip", ZoneNames::STACK);
    const int handBefore = size(players[0], ZoneNames::HAND);
    const int deckBefore = size(players[0], ZoneNames::DECK);

    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), handBefore);
    EXPECT_EQ(size(players[0], ZoneNames::DECK), deckBefore);
    const auto refusals = noticesOf(ges, Event_GameLogNotice::RESOLVE_REFUSED);
    ASSERT_EQ(refusals.size(), 1);
    EXPECT_NE(QString::fromStdString(refusals[0].reason()).indexOf(QLatin1String("Test Body")), -1);
}

TEST_F(DrawReplaceTest, BodyLineStillRefusesConnive)
{
    startGame();
    put(players[0], "Test Body");
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *spell = put(players[0], "Test Connive", ZoneNames::STACK);
    ASSERT_EQ(aim(players[0], spell, bear), Response::RespOk);
    const int deckBefore = size(players[0], ZoneNames::DECK);

    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(size(players[0], ZoneNames::DECK), deckBefore);
}

TEST_F(DrawReplaceTest, BodyLineStillLeavesTheLearnDrawManual)
{
    startGame();
    emptyHand(players[0]);
    put(players[0], "Test Body");
    put(players[0], "Test Bear", ZoneNames::HAND);
    Server_Card *spell = put(players[0], "Test Learn", ZoneNames::STACK);
    const int deckBefore = size(players[0], ZoneNames::DECK);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    Command_PromptResponse pickMode;
    pickMode.set_prompt_id(lastPrompt(ges).prompt().prompt_id());
    pickMode.add_option(1); // rummage
    GameEventStorage second;
    ASSERT_EQ(players[0]->cmdPromptResponse(pickMode, rc, second), Response::RespOk);
    Command_PromptResponse choose;
    choose.set_prompt_id(lastPrompt(second).prompt().prompt_id());
    choose.add_option(0);
    GameEventStorage third;
    // The body is seen while planning, so the whole Learn is refused before the discard.
    EXPECT_NE(players[0]->cmdPromptResponse(choose, rc, third), Response::RespOk);

    EXPECT_EQ(size(players[0], ZoneNames::DECK), deckBefore);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), 1);
}

TEST_F(DrawReplaceTest, BodyLineStillLeavesTheCyclingDrawManual)
{
    startGame();
    put(players[0], "Test Body");
    Server_Card *cycler = put(players[0], "Test Cycler", ZoneNames::HAND);
    const int deckBefore = size(players[0], ZoneNames::DECK);

    Command_ActivateAbility cmd;
    cmd.set_zone(ZoneNames::HAND);
    cmd.set_card_id(cycler->getId());
    cmd.set_cycle(true);
    cmd.set_pay_cost(true);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdActivateAbility(cmd, rc, ges), Response::RespOk);

    EXPECT_EQ(size(players[0], ZoneNames::DECK), deckBefore);
    const auto cycled = noticesOf(ges, Event_GameLogNotice::CYCLED);
    ASSERT_EQ(cycled.size(), 1);
    EXPECT_EQ(cycled[0].value(), 0);
    EXPECT_NE(QString::fromStdString(cycled[0].reason()).indexOf(QLatin1String("Test Body")), -1);
}

TEST_F(DrawReplaceTest, BodyLineStillRefusesTheMonarchDraw)
{
    startGame(true);
    {
        GameEventStorage ges;
        game->setDesignationHolder(Command_SetDesignation::MONARCH, players[0]->getPlayerId(), ges);
    }
    put(players[0], "Test Body");
    uis[0]->notices.clear();
    const int handBefore = size(players[0], ZoneNames::HAND);

    game->setActivePhase(kEndStep);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), handBefore);
    EXPECT_EQ(uis[0]->noticeCount(Event_GameLogNotice::MONARCH_DRAW), 0);
    EXPECT_EQ(uis[0]->noticeCount(Event_GameLogNotice::RESOLVE_REFUSED), 1);
}

TEST_F(DrawReplaceTest, TeferisInsightSkipsFirstDrawInDrawStepAndDoublesOthers)
{
    startGame();
    put(players[0], "Test Insight");
    put(players[0], "Test Reflection");
    game->setActivePhase(kDrawStep);
    Server_Card *spell = put(players[0], "Test Cantrip", ZoneNames::STACK);
    const int handBefore = size(players[0], ZoneNames::HAND);
    const int deckBefore = size(players[0], ZoneNames::DECK);

    // First draw in draw step: Reflection splits into 2; 1st draw is not doubled by Insight, 2nd draw IS -> 3 total.
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), handBefore + 3);
    EXPECT_EQ(size(players[0], ZoneNames::DECK), deckBefore - 3);
}

TEST_F(DrawReplaceTest, FirstExtraDrawOfTheTurnDrawsFourOnce)
{
    startGame();
    put(players[0], "Test Firstextra");
    game->setActivePhase(kMain1);
    Server_Card *first = put(players[0], "Test Cantrip", ZoneNames::STACK);
    Server_Card *second = put(players[0], "Test Cantrip", ZoneNames::STACK);
    const int handBefore = size(players[0], ZoneNames::HAND);
    const int deckBefore = size(players[0], ZoneNames::DECK);
    {
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], first, ges), Response::RespOk);
    }
    EXPECT_EQ(size(players[0], ZoneNames::HAND), handBefore + 4);
    EXPECT_EQ(size(players[0], ZoneNames::DECK), deckBefore - 4);
    {
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], second, ges), Response::RespOk);
    }
    // The second draw of the turn is drawn normally.
    EXPECT_EQ(size(players[0], ZoneNames::HAND), handBefore + 5);
    EXPECT_EQ(size(players[0], ZoneNames::DECK), deckBefore - 5);
}

TEST_F(DrawReplaceTest, FirstExtraDrawRefusesAMultiCardDraw)
{
    startGame();
    put(players[0], "Test Firstextra");
    game->setActivePhase(kMain1);
    Server_Card *spell = put(players[0], "Test Draw Three", ZoneNames::STACK);
    const int handBefore = size(players[0], ZoneNames::HAND);
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), handBefore);
    EXPECT_EQ(noticesOf(ges, Event_GameLogNotice::RESOLVE_REFUSED).size(), 1);
}

TEST_F(DrawReplaceTest, FirstExtraDrawRefusesCardsAfterTheDrawStepsOwnCard)
{
    startGame();
    put(players[0], "Test Firstextra");
    game->setActivePhase(kDrawStep);
    Server_Card *spell = put(players[0], "Test Draw Three", ZoneNames::STACK);
    const int handBefore = size(players[0], ZoneNames::HAND);
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), handBefore);
}

TEST_F(DrawReplaceTest, FirstExtraDrawWithADoublerSpendsTheLineOnTheFirstSubDraw)
{
    startGame();
    put(players[0], "Test Firstextra");
    put(players[0], "Test Reflection");
    game->setActivePhase(kMain1);
    Server_Card *spell = put(players[0], "Test Cantrip", ZoneNames::STACK);
    const int handBefore = size(players[0], ZoneNames::HAND);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    // Doubler first: 2 draws, only the first is the extra one (4 + 1 = 5). Draw four first: each of the 4 doubled
    // (8). The drawing player picks the order, so the better one is used; the line is never spent twice (4 + 4).
    EXPECT_EQ(size(players[0], ZoneNames::HAND), handBefore + 8);
}

TEST_F(DrawReplaceTest, FirstExtraDrawAfterTheDrawStepWithOneEarlierDrawIsNotGuessed)
{
    startGame();
    game->setActivePhase(kMain1);
    Server_Card *early = put(players[0], "Test Cantrip", ZoneNames::STACK);
    {
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], early, ges), Response::RespOk);
    }
    put(players[0], "Test Firstextra");
    Server_Card *spell = put(players[0], "Test Cantrip", ZoneNames::STACK);
    const int handBefore = size(players[0], ZoneNames::HAND);
    GameEventStorage ges;
    // One earlier draw may be the draw step's card or a cantrip: never turned into draw four on a guess.
    const Response::ResponseCode rc = resolve(players[0], spell, ges);
    if (rc == Response::RespOk) {
        EXPECT_LE(size(players[0], ZoneNames::HAND), handBefore + 1);
    }
}

TEST_F(DrawReplaceTest, FirstExtraDrawSparesTheDrawStepCard)
{
    startGame();
    put(players[0], "Test Firstextra");
    game->setActivePhase(kDrawStep);
    Server_Card *spell = put(players[0], "Test Cantrip", ZoneNames::STACK);
    const int handBefore = size(players[0], ZoneNames::HAND);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    // The first draw in the draw step is not an extra one.
    EXPECT_EQ(size(players[0], ZoneNames::HAND), handBefore + 1);
}

TEST_F(DrawReplaceTest, FirstExtraDrawSplitByADoublerInTheDrawStepDrawsFourOnTheSecondSubDraw)
{
    startGame();
    put(players[0], "Test Firstextra");
    put(players[0], "Test Reflection");
    game->setActivePhase(kDrawStep);
    Server_Card *spell = put(players[0], "Test Cantrip", ZoneNames::STACK);
    const int handBefore = size(players[0], ZoneNames::HAND);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    // Two sub-draws: the first is the draw step's own card, the second is the first extra one (CR 121.6): 1 + 4.
    EXPECT_EQ(size(players[0], ZoneNames::HAND), handBefore + 5);
}

TEST_F(DrawReplaceTest, FirstExtraDrawInTheDrawStepAfterAnEarlierDrawIsNotGuessed)
{
    startGame();
    game->setActivePhase(kUpkeep);
    Server_Card *early = put(players[0], "Test Cantrip", ZoneNames::STACK);
    {
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], early, ges), Response::RespOk);
    }
    put(players[0], "Test Firstextra");
    game->setActivePhase(kDrawStep);
    Server_Card *spell = put(players[0], "Test Cantrip", ZoneNames::STACK);
    const int handBefore = size(players[0], ZoneNames::HAND);
    GameEventStorage ges;
    // The upkeep draw is not the draw step's card and the history cannot tell: never draw four on a guess.
    const Response::ResponseCode rc = resolve(players[0], spell, ges);
    if (rc == Response::RespOk) {
        EXPECT_LE(size(players[0], ZoneNames::HAND), handBefore + 1);
    }
}

TEST_F(DrawReplaceTest, BloodScrivenerAppliesOnlyWhenHellbentAndUndoes)
{
    startGame();
    put(players[0], "Test Scrivener");
    put(players[0], "Test Reflection");
    emptyHand(players[0]);
    const int lifeBefore = players[0]->getLifeTotal();
    Server_Card *spell = put(players[0], "Test Cantrip", ZoneNames::STACK);
    const int deckBefore = size(players[0], ZoneNames::DECK);

    // Blood Scrivener first (lose 1, draw 2) then Reflection (draw 4 total, 1 life lost) dominates Reflection first (3
    // draws).
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), 4);
    EXPECT_EQ(size(players[0], ZoneNames::DECK), deckBefore - 4);
    EXPECT_EQ(players[0]->getLifeTotal(), lifeBefore - 1);

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), 0);
    EXPECT_EQ(size(players[0], ZoneNames::DECK), deckBefore);
    EXPECT_EQ(players[0]->getLifeTotal(), lifeBefore);
}

TEST_F(DrawReplaceTest, ConniveWithOpponentsReflectionAutomates)
{
    startGame();
    put(players[1], "Test Reflection");
    Server_Card *bear = put(players[0], "Test Bear");
    emptyHand(players[0]);
    Server_Card *spell = put(players[0], "Test Connive", ZoneNames::STACK);
    ASSERT_EQ(aim(players[0], spell, bear), Response::RespOk);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), 0);

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
}

TEST_F(DrawReplaceTest, RememberedDrawIsReplaced)
{
    startGame();
    put(players[0], "Test Reflection");
    Server_Card *spell = put(players[0], "Test Remember Draw", ZoneNames::STACK);
    const int handBefore = size(players[0], ZoneNames::HAND);
    const int deckBefore = size(players[0], ZoneNames::DECK);
    const int exileBefore = size(players[0], ZoneNames::EXILE);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    // Draws 2 via Thought Reflection, then Remembered exiles both drawn cards -> hand unchanged, deck -2, exile +2.
    EXPECT_EQ(size(players[0], ZoneNames::HAND), handBefore);
    EXPECT_EQ(size(players[0], ZoneNames::DECK), deckBefore - 2);
    EXPECT_EQ(size(players[0], ZoneNames::EXILE), exileBefore + 2);

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), handBefore);
    EXPECT_EQ(size(players[0], ZoneNames::DECK), deckBefore);
    EXPECT_EQ(size(players[0], ZoneNames::EXILE), exileBefore);
}

TEST_F(DrawReplaceTest, EmptyLibraryWithThoughtReflectionStillAnnouncesLoss)
{
    startGame(true);
    {
        GameEventStorage ges;
        game->setDesignationHolder(Command_SetDesignation::MONARCH, players[0]->getPlayerId(), ges);
    }
    put(players[0], "Test Reflection");
    leaveInLibrary(players[0], 0);
    uis[0]->notices.clear();

    game->setActivePhase(kEndStep);
    EXPECT_EQ(uis[0]->noticeCount(Event_GameLogNotice::EMPTY_LIBRARY_DRAW), 1);
    EXPECT_EQ(uis[0]->noticeCount(Event_GameLogNotice::RESOLVE_REFUSED), 0);
}

} // namespace

// C1-5: a supported `ReplaceWith$ <DB$ WinsGame>` line on an empty library applies to the draws an effect makes.
// Manual draws and the draw step never go through the draw gate, so they stay literal.
namespace
{
Event_PromptRequest concedeAsk(const GameEventStorage &ges)
{
    for (const auto *item : ges.getGameEventList()) {
        if (item->getGameEvent().HasExtension(Event_PromptRequest::ext) &&
            !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
            return item->getGameEvent().GetExtension(Event_PromptRequest::ext);
        }
    }
    return {};
}
} // namespace

TEST_F(DrawReplaceTest, WinBodyDrawsWhatIsLeftThenOffersTheConcede)
{
    startGame();
    put(players[0], "Test Maniac");
    Server_Card *spell = put(players[0], "Test Draw Three", ZoneNames::STACK);
    leaveInLibrary(players[0], 2);
    const int handBefore = size(players[0], ZoneNames::HAND);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    // The question is asked before anything moves, like every other prompt of a resolve.
    EXPECT_EQ(size(players[0], ZoneNames::HAND), handBefore);
    const Event_PromptRequest ask = concedeAsk(ges);
    ASSERT_TRUE(ask.has_prompt()); // the opponent is asked whether to concede
    EXPECT_EQ(ask.prompt().kind(), ServerInfo_Prompt::CONFIRM);
    Command_PromptResponse keep;
    keep.set_prompt_id(ask.prompt().prompt_id());
    keep.add_option(1); // keep playing
    GameEventStorage done;
    ASSERT_EQ(players[1]->cmdPromptResponse(keep, rc, done), Response::RespOk);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), handBefore + 2); // the two cards the library held
    EXPECT_EQ(size(players[0], ZoneNames::DECK), 0);
    EXPECT_FALSE(players[1]->getConceded());
    EXPECT_FALSE(players[0]->getConceded());
    EXPECT_TRUE(game->getGameStarted());

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), handBefore);
    EXPECT_EQ(size(players[0], ZoneNames::DECK), 2);
}

TEST_F(DrawReplaceTest, WinBodyDoesNotRunWhenTheLibraryHoldsEveryDraw)
{
    startGame();
    put(players[0], "Test Maniac");
    Server_Card *spell = put(players[0], "Test Draw Three", ZoneNames::STACK);
    leaveInLibrary(players[0], 3);
    const int handBefore = size(players[0], ZoneNames::HAND);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), handBefore + 3);
    for (const auto *item : ges.getGameEventList()) {
        EXPECT_FALSE(item->getGameEvent().HasExtension(Event_PromptRequest::ext));
    }
}

TEST_F(DrawReplaceTest, WinBodyRunsOnAnEmptyLibrary)
{
    startGame();
    put(players[0], "Test Maniac");
    Server_Card *spell = put(players[0], "Test Cantrip", ZoneNames::STACK);
    leaveInLibrary(players[0], 0);
    const int handBefore = size(players[0], ZoneNames::HAND);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), handBefore);
    bool asked = false;
    for (const auto *item : ges.getGameEventList()) {
        asked = asked || item->getGameEvent().HasExtension(Event_PromptRequest::ext);
    }
    EXPECT_TRUE(asked);
}

TEST_F(DrawReplaceTest, WinBodyCountsDoubledDraws)
{
    startGame();
    put(players[0], "Test Maniac");
    put(players[0], "Test Reflection");
    Server_Card *spell = put(players[0], "Test Cantrip", ZoneNames::STACK);
    leaveInLibrary(players[0], 1);
    const int handBefore = size(players[0], ZoneNames::HAND);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk); // one draw doubled to two with one card left
    const Event_PromptRequest ask = concedeAsk(ges);
    ASSERT_TRUE(ask.has_prompt());
    Command_PromptResponse keep;
    keep.set_prompt_id(ask.prompt().prompt_id());
    keep.add_option(1);
    GameEventStorage done;
    ASSERT_EQ(players[1]->cmdPromptResponse(keep, rc, done), Response::RespOk);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), handBefore + 1); // the one card left, then the win
}

TEST_F(DrawReplaceTest, WinBodyOnlyAppliesToItsControllersDraws)
{
    startGame();
    put(players[0], "Test Maniac");
    Server_Card *spell = put(players[1], "Test Cantrip", ZoneNames::STACK);
    leaveInLibrary(players[1], 0);
    const int handBefore = size(players[1], ZoneNames::HAND);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[1], spell, ges), Response::RespOk);
    EXPECT_EQ(size(players[1], ZoneNames::HAND), handBefore);
    for (const auto *item : ges.getGameEventList()) {
        EXPECT_FALSE(item->getGameEvent().HasExtension(Event_PromptRequest::ext));
    }
}

// #4432: with Notion Thief and Laboratory Maniac, "each player draws a card" makes the holder draw twice. Two cards are
// enough for that in both player orders, so nobody wins.
TEST_F(DrawReplaceTest, AReplacedDrawTakesOneCardFromTheLibraryNotTwo)
{
    for (const int seat : {0, 1}) {
        SCOPED_TRACE(seat);
        delete game;
        game = nullptr;
        startGame();
        Server_Player *holder = players[seat];
        Server_Player *other = players[1 - seat];
        put(holder, "Test Thief");
        put(holder, "Test Maniac");
        Server_Card *bell = put(holder, "Test Bell", ZoneNames::STACK);
        leaveInLibrary(holder, 2);
        const int hand = size(holder, ZoneNames::HAND);
        const int otherHand = size(other, ZoneNames::HAND);

        GameEventStorage ges;
        ASSERT_EQ(resolve(holder, bell, ges), Response::RespOk);
        EXPECT_FALSE(concedeAsk(ges).has_prompt());
        EXPECT_EQ(size(holder, ZoneNames::HAND), hand + 2);
        EXPECT_EQ(size(holder, ZoneNames::DECK), 0);
        EXPECT_EQ(size(other, ZoneNames::HAND), otherHand);

        GameEventStorage undone;
        ASSERT_EQ(undoResolve(holder, undone), Response::RespOk);
        EXPECT_EQ(size(holder, ZoneNames::HAND), hand);
        EXPECT_EQ(size(holder, ZoneNames::DECK), 2);
    }
}

// One card for the two draws, the other player's first: the holder's own draw finds the library empty and wins.
TEST_F(DrawReplaceTest, AReplacedDrawThatEmptiesTheLibraryStillLetsTheNextOneWin)
{
    startGame();
    put(players[1], "Test Thief");
    put(players[1], "Test Maniac");
    Server_Card *bell = put(players[1], "Test Bell", ZoneNames::STACK);
    leaveInLibrary(players[1], 1);
    const int hand = size(players[1], ZoneNames::HAND);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[1], bell, ges), Response::RespOk);
    const Event_PromptRequest ask = concedeAsk(ges);
    ASSERT_TRUE(ask.has_prompt());
    Command_PromptResponse keep;
    keep.set_prompt_id(ask.prompt().prompt_id());
    keep.add_option(1); // keep playing
    GameEventStorage done;
    ASSERT_EQ(players[0]->cmdPromptResponse(keep, rc, done), Response::RespOk);
    EXPECT_EQ(size(players[1], ZoneNames::HAND), hand + 1);

    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[1], undone), Response::RespOk);
    EXPECT_EQ(size(players[1], ZoneNames::HAND), hand);
    EXPECT_EQ(size(players[1], ZoneNames::DECK), 1);
}

// The holder first: their own draw empties the library, so the one they get from the other player would win. The server
// can't run that body inside another one and leaves it to the player, rather than draw from an empty library.
TEST_F(DrawReplaceTest, ADrawHandedToAPlayerSeesWhatTheyAlreadyDrew)
{
    startGame();
    put(players[0], "Test Thief");
    put(players[0], "Test Maniac");
    Server_Card *bell = put(players[0], "Test Bell", ZoneNames::STACK);
    leaveInLibrary(players[0], 1);
    const int hand = size(players[0], ZoneNames::HAND);

    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], bell, ges), Response::RespOk);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), hand);
    EXPECT_EQ(size(players[0], ZoneNames::DECK), 1);
}

// Without Laboratory Maniac the second draw is one from an empty library: nobody wins, and the holder has only the one
// card. (The loss isn't announced while a Notion Thief is around: see drawReplacerNear.)
TEST_F(DrawReplaceTest, AReplacedDrawFromAnEmptyLibraryDoesNotWinWithoutAWinLine)
{
    for (const int seat : {0, 1}) {
        SCOPED_TRACE(seat);
        delete game;
        game = nullptr;
        startGame();
        put(players[seat], "Test Thief");
        Server_Card *bell = put(players[seat], "Test Bell", ZoneNames::STACK);
        leaveInLibrary(players[seat], 1);
        const int hand = size(players[seat], ZoneNames::HAND);

        GameEventStorage ges;
        ASSERT_EQ(resolve(players[seat], bell, ges), Response::RespOk);
        EXPECT_FALSE(concedeAsk(ges).has_prompt());
        EXPECT_EQ(size(players[seat], ZoneNames::HAND), hand + 1);
        EXPECT_EQ(size(players[seat], ZoneNames::DECK), 0);
    }
}

// A draw that remembers its cards counts once for the links after it too.
TEST_F(DrawReplaceTest, ARememberedReplacedDrawCountsOnceForTheNextLink)
{
    startGame();
    put(players[0], "Test Thief");
    put(players[0], "Test Maniac");
    Server_Card *bell = put(players[0], "Test Remember Bell", ZoneNames::STACK);
    leaveInLibrary(players[0], 2);
    const int hand = size(players[0], ZoneNames::HAND);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], bell, ges), Response::RespOk);
    EXPECT_FALSE(concedeAsk(ges).has_prompt());
    EXPECT_EQ(size(players[0], ZoneNames::HAND), hand + 2);
    EXPECT_EQ(size(players[0], ZoneNames::DECK), 0);
}

// #4433: Temple Bell with Underrealm Lich, in both player orders: the holder looks at three cards of their own library
// and the other player draws, since neither uses the other's library.
TEST_F(DrawReplaceTest, ADigBodyRunsBesideAnotherPlayersDraw)
{
    for (const int seat : {0, 1}) {
        SCOPED_TRACE(seat);
        delete game;
        game = nullptr;
        startGame();
        Server_Player *holder = players[seat];
        Server_Player *other = players[1 - seat];
        put(holder, "Test Lich");
        Server_Card *bell = put(players[0], "Test Bell", ZoneNames::STACK);
        const int hand = size(holder, ZoneNames::HAND);
        const int deck = size(holder, ZoneNames::DECK);
        const int grave = size(holder, ZoneNames::GRAVE);
        const int otherHand = size(other, ZoneNames::HAND);
        const int otherDeck = size(other, ZoneNames::DECK);

        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], bell, ges), Response::RespOk);
        const PendingResolve *pending = game->getPendingResolve();
        ASSERT_NE(pending, nullptr);
        EXPECT_EQ(pending->spec.responderId, holder->getPlayerId());
        EXPECT_EQ(pending->spec.options.size(), 3);
        Command_PromptResponse take;
        take.set_prompt_id(pending->promptId);
        take.add_option(0);
        GameEventStorage done;
        ASSERT_EQ(holder->cmdPromptResponse(take, rc, done), Response::RespOk);
        EXPECT_EQ(game->getPendingResolve(), nullptr);
        EXPECT_EQ(size(holder, ZoneNames::HAND), hand + 1);
        EXPECT_EQ(size(holder, ZoneNames::DECK), deck - 3);
        EXPECT_EQ(size(holder, ZoneNames::GRAVE), grave + 2 + (seat == 0 ? 1 : 0)); // the Bell is player 0's sorcery
        EXPECT_EQ(size(other, ZoneNames::HAND), otherHand + 1);
        EXPECT_EQ(size(other, ZoneNames::DECK), otherDeck - 1);

        GameEventStorage undone;
        ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
        EXPECT_EQ(size(holder, ZoneNames::HAND), hand);
        EXPECT_EQ(size(holder, ZoneNames::DECK), deck);
        EXPECT_EQ(size(holder, ZoneNames::GRAVE), grave);
        EXPECT_EQ(size(other, ZoneNames::HAND), otherHand);
        EXPECT_EQ(size(other, ZoneNames::DECK), otherDeck);
    }
}
