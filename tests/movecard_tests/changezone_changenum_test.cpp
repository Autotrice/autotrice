/** @file changezone_changenum_test.cpp
 *  @brief J4a: ChangeZone ChangeNum amounts (37 cards): J4a: ChangeZone ChangeNum amounts (37 cards)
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
#include <libcockatrice/protocol/pb/response.pb.h>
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
    {"deny", "Name:Test Deny\nManaCost:1 U\nTypes:Sorcery\n"
             "A:SP$ ChangeZone | Origin$ Library | Destination$ Exile | ValidTgts$ Player | ChangeType$ Card | "
             "ChangeNum$ 2 | IsCurse$ True\n"},
    {"xdeny", "Name:Test Xdeny\nManaCost:1 U\nTypes:Sorcery\n"
              "A:SP$ ChangeZone | Origin$ Library | Destination$ Graveyard | ValidTgts$ Player | ChangeType$ Card | "
              "ChangeNum$ X | IsCurse$ True | Shuffle$ True\nSVar:X:Count$Valid Creature.YouCtrl\n"},
    {"fetch", "Name:Test Fetch\nManaCost:1 U\nTypes:Sorcery\n"
              "A:SP$ ChangeZone | Origin$ Library | Destination$ Battlefield | ValidTgts$ Player | "
              "ChangeType$ Card | ChangeNum$ 2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Deny", "Test Xdeny", "Test Fetch"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ChangezoneChangenumTest : public ::testing::Test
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
};

static int count(Server_Player *player, const char *zoneName)
{
    return player->getZones().value(zoneName)->getCards().size();
}

static QList<int> libraryIds(Server_Player *player)
{
    QList<int> ids;
    for (const Server_Card *card : player->getZones().value(ZoneNames::DECK)->getCards()) {
        ids.append(card->getId());
    }
    return ids;
}

static void aim(Server_Player *caster, Server_Card *spell, Server_Player *target)
{
    Command_CreateArrow cmd;
    cmd.set_start_player_id(caster->getPlayerId());
    cmd.set_start_zone(ZoneNames::STACK);
    cmd.set_start_card_id(spell->getId());
    cmd.set_target_player_id(target->getPlayerId());
    cmd.set_target_card_id(-1);
    ResponseContainer rc(0);
    GameEventStorage ges;
    EXPECT_EQ(caster->cmdCreateArrow(cmd, rc, ges), Response::RespOk);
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

/// Answers the caster's search prompt with the first @p n options (the prompt may offer more). Nobody else may answer.
static void pickFirst(ChangezoneChangenumTest *,
                      Server_Player *caster,
                      Server_Player *other,
                      const Event_PromptRequest &request,
                      int n)
{
    Command_PromptResponse reply;
    reply.set_prompt_id(request.prompt().prompt_id());
    for (int i = 0; i < n; ++i) {
        reply.add_option(i);
    }
    ResponseContainer rc(0);
    GameEventStorage wrong;
    EXPECT_NE(other->cmdPromptResponse(reply, rc, wrong), Response::RespOk) << "only the caster searches";
    GameEventStorage done;
    ASSERT_EQ(caster->cmdPromptResponse(reply, rc, done), Response::RespOk);
}

// "Search target player's library for up to two cards and exile them": the caster picks, the cards go to the
// target's exile, and the target's library (not the caster's) is touched.
TEST_F(ChangezoneChangenumTest, CasterSearchesTargetedPlayersLibraryForAnIntegerAmount)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Deny", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    aim(players[0], spell, players[1]);
    const int deckA = count(players[0], ZoneNames::DECK);
    const int deckB = count(players[1], ZoneNames::DECK);
    const QList<int> beforeB = libraryIds(players[1]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest request = requestOf(ges);
    ASSERT_GE(request.prompt().options_size(), 2);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE), 0) << "nothing moves until the caster answers";
    pickFirst(this, players[0], players[1], request, 2);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE), 2);
    EXPECT_EQ(count(players[1], ZoneNames::DECK), deckB - 2);
    EXPECT_EQ(count(players[0], ZoneNames::EXILE), 0);
    EXPECT_EQ(count(players[0], ZoneNames::DECK), deckA);
    ASSERT_NE(libraryIds(players[1]), beforeB) << "the search shuffled the target's library";
    // The shuffle is taken back: the target's library gets its old order and the two cards again.
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE), 0);
    EXPECT_EQ(libraryIds(players[1]), beforeB) << "the order the shuffle replaced is back";
}

// `ChangeNum$ X` (a count of the caster's creatures): the amount is worked out when the spell resolves.
TEST_F(ChangezoneChangenumTest, CountAmountLimitsHowManyCardsTheCasterMayTake)
{
    startGame();
    put(players[0], "Test Bear");
    put(players[0], "Test Bear");
    put(players[0], "Test Bear");
    Server_Card *spell = put(players[0], "Test Xdeny", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    aim(players[0], spell, players[2]);
    const int deckC = count(players[2], ZoneNames::DECK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest request = requestOf(ges);
    ASSERT_GE(request.prompt().options_size(), 3);
    pickFirst(this, players[0], players[2], request, 3);
    EXPECT_EQ(count(players[2], ZoneNames::GRAVE), 3);
    EXPECT_EQ(count(players[2], ZoneNames::DECK), deckC - 3);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE), 1) << "only the resolved spell";
}

// X = 0: nothing is searched for, the spell still resolves.
TEST_F(ChangezoneChangenumTest, CountOfZeroTakesNothing)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Xdeny", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    aim(players[0], spell, players[1]);
    const int deckB = count(players[1], ZoneNames::DECK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE), 0);
    EXPECT_EQ(count(players[1], ZoneNames::DECK), deckB);
}

TEST_F(ChangezoneChangenumTest, AutomationOffMovesNothing)
{
    startGame(false, false);
    Server_Card *spell = put(players[0], "Test Deny", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    aim(players[0], spell, players[1]);
    const int deckB = count(players[1], ZoneNames::DECK);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE), 0);
    EXPECT_EQ(count(players[1], ZoneNames::DECK), deckB);
}

// Onto the battlefield from another player's library stays manual (who controls it, ETB for the owner).
TEST_F(ChangezoneChangenumTest, TargetedSearchToTheBattlefieldStaysManual)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Fetch", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    aim(players[0], spell, players[1]);
    const int deckB = count(players[1], ZoneNames::DECK);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE), 0);
    EXPECT_EQ(count(players[1], ZoneNames::DECK), deckB);
}

} // namespace
