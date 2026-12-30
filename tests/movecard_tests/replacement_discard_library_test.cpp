/** @file replacement_discard_library_test.cpp
 *  @brief Optional Moved replacement: discarded card may go to the top of the library: Optional Moved replacement:
 * discarded card may go to the top of the library Uses made-up scripts only.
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
    int getPromptTimeoutSeconds() const override
    {
        return 1;
    }
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"wrath", "Name:Test Wrath\nManaCost:2 W W\nTypes:Sorcery\n"},
    {"discarder",
     "Name:Test Discarder\nManaCost:B\nTypes:Sorcery\nA:SP$ Discard | Defined$ You | NumCards$ 1 | Mode$ TgtChoose\n"},
    {"leng",
     "Name:Test Leng\nManaCost:2\nTypes:Artifact\n"
     "R:Event$ Moved | ActiveZones$ Battlefield | ValidCard$ Card.YouCtrl | Destination$ Graveyard | "
     "Discard$ True | EffectOnly$ True | Optional$ True | ReplaceWith$ Top | Description$ top\n"
     "SVar:Top:DB$ ChangeZone | Origin$ All | Destination$ Library | NoShuffle$ True | Defined$ ReplacedCard\n"},
    {"madman", "Name:Test Madman\nManaCost:2 B\nTypes:Creature\nPT:2/2\nK:Madness:B\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard(i % 5 == 0   ? "Test Bear"
                     : i % 5 == 1 ? "Test Leng"
                     : i % 5 == 2 ? "Test Discarder"
                     : i % 5 == 3 ? "Test Wrath"
                                  : "Test Madman",
                     "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ReplacementDiscardLibraryTest : public ::testing::Test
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

    static QString noticeText(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }
};

Response::ResponseCode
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

unsigned optionWith(const Event_PromptRequest &req, const char *part)
{
    for (int i = 0; i < req.prompt().options_size(); ++i) {
        if (QString::fromStdString(req.prompt().options(i).label())
                .contains(QLatin1String(part), Qt::CaseInsensitive)) {
            return unsigned(i);
        }
    }
    return 99;
}

int count(Server_Player *player, const char *zone, const QString &name)
{
    int n = 0;
    for (const Server_Card *card : player->getZones().value(zone)->getCards()) {
        n += card->getName() == name ? 1 : 0;
    }
    return n;
}

void emptyHand(Server_Player *player)
{
    Server_CardZone *hand = player->getZones().value(ZoneNames::HAND);
    Server_CardZone *grave = player->getZones().value(ZoneNames::GRAVE);
    for (Server_Card *c : hand->getCards()) {
        CardToMove move;
        move.set_card_id(c->getId());
        GameEventStorage ges;
        EXPECT_EQ(player->moveCard(ges, hand, {&move}, grave, 0, 0), Response::RespOk);
    }
}

/// Test Wrath alone in players[0]'s hand, Test Leng on the table of @p holder, and the discarder resolved. Returns
/// the prompt the discard opened (empty when none).
#define SET_UP_DISCARD(holder)                                                                                         \
    startGame();                                                                                                       \
    emptyHand(players[0]);                                                                                             \
    put(players[0], "Test Wrath", ZoneNames::HAND);                                                                    \
    put(holder, "Test Leng", ZoneNames::TABLE);                                                                        \
    Server_Card *spell = put(players[0], "Test Discarder", ZoneNames::STACK);                                          \
    const int deckBefore = zone(players[0], ZoneNames::DECK)->getCards().size();                                       \
    ASSERT_NE(spell, nullptr);                                                                                         \
    ASSERT_NE(zone(players[0], ZoneNames::DECK)->getCards().first()->getName(), QStringLiteral("Test Wrath"));         \
    GameEventStorage ges;                                                                                              \
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);                                                      \
    const Event_PromptRequest req = requestOf(ges);

TEST_F(ReplacementDiscardLibraryTest, OwnerPutsTheDiscardedCardOnTopOfTheLibrary)
{
    SET_UP_DISCARD(players[0])
    ASSERT_EQ(req.prompt().options_size(), 2);
    EXPECT_EQ(req.prompt().responder_player_id(), players[0]->getPlayerId());
    EXPECT_EQ(count(players[0], ZoneNames::HAND, "Test Wrath"), 1); // nothing moved before the answer
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], req.prompt().prompt_id(), {optionWith(req, "top")}, done), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::HAND, "Test Wrath"), 0);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Wrath"), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), deckBefore + 1);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().first()->getName(), QStringLiteral("Test Wrath"));
}

TEST_F(ReplacementDiscardLibraryTest, OwnerMayDeclineAndTheCardGoesToTheGraveyard)
{
    SET_UP_DISCARD(players[0])
    ASSERT_EQ(req.prompt().options_size(), 2);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], req.prompt().prompt_id(), {optionWith(req, "graveyard")}, done), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Wrath"), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), deckBefore);
}

TEST_F(ReplacementDiscardLibraryTest, UndoResolveTakesTheCardBackFromTheLibrary)
{
    SET_UP_DISCARD(players[0])
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], req.prompt().prompt_id(), {optionWith(req, "top")}, done), Response::RespOk);
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk) << noticeText(undo).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::HAND, "Test Wrath"), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), deckBefore);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Wrath"), 0);
}

TEST_F(ReplacementDiscardLibraryTest, ANeighboursLineDoesNotApplyToMyDiscard)
{
    SET_UP_DISCARD(players[1])
    EXPECT_EQ(req.prompt().options_size(), 0); // YouCtrl: the line is about its controller's own cards
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Wrath"), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), deckBefore);
}

TEST_F(ReplacementDiscardLibraryTest, ManualMovesToTheGraveyardAreNotReplaced)
{
    startGame();
    emptyHand(players[0]);
    put(players[0], "Test Wrath", ZoneNames::HAND);
    put(players[0], "Test Leng", ZoneNames::TABLE);
    emptyHand(players[0]); // moves by hand: the player decides, the server never replaces them
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Wrath"), 1);
}

TEST_F(ReplacementDiscardLibraryTest, TwoOptionalLinesRefuseInsteadOfDiscardingToGraveyard)
{
    startGame();
    emptyHand(players[0]);
    put(players[0], "Test Wrath", ZoneNames::HAND);
    put(players[0], "Test Leng", ZoneNames::TABLE);
    put(players[0], "Test Leng", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Discarder", ZoneNames::STACK);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespContextError);
    EXPECT_EQ(count(players[0], ZoneNames::HAND, "Test Wrath"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Wrath"), 0);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Discarder"), 1);
}

TEST_F(ReplacementDiscardLibraryTest, OptionalLineWithMadnessRefusesInsteadOfDiscardingToGraveyard)
{
    startGame();
    emptyHand(players[0]);
    put(players[0], "Test Madman", ZoneNames::HAND);
    put(players[0], "Test Leng", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Discarder", ZoneNames::STACK);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespContextError);
    EXPECT_EQ(count(players[0], ZoneNames::HAND, "Test Madman"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Madman"), 0);
    EXPECT_EQ(count(players[0], ZoneNames::EXILE, "Test Madman"), 0);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Discarder"), 1);
}

} // namespace
