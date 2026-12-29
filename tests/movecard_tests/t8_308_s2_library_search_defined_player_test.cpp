/** @file t8_308_s2_library_search_defined_player_test.cpp
 *  @brief Oath of Lieges: the player whose upkeep it is chooses a target opponent with more lands and may search
 * their own library for a basic land (DefinedPlayer$ / Chooser$ / TargetingPlayer$ TriggeredPlayer).
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_move_card_struct.h"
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
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// The server code links against one shared RNG handle (the deck is shuffled when the game starts).
RNG_Abstract *rng = nullptr;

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
    rules::CardScriptLibrary library;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

const char *kScripts[][2] = {
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"oath",
     "Name:Oath of Lieges\nManaCost:1 W\nTypes:Enchantment\n"
     "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ Player | Execute$ LiegesSearch | TriggerZones$ Battlefield\n"
     "SVar:LiegesSearch:DB$ ChangeZone | TargetingPlayer$ TriggeredPlayer | ValidTgts$ Player.OpponentOf "
     "TriggeredPlayer+withMoreLandsThanTriggeredPlayer | DefinedPlayer$ TriggeredPlayer | Chooser$ TriggeredPlayer | "
     "Origin$ Library | Destination$ Battlefield | ChangeType$ Land.Basic | Optional$ True | "
     "ShuffleNonMandatory$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Oath of Lieges", "main");
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class OathTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (int i = 0; i < 2; ++i) {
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
                          .commanderRules = false,
                          .automateCardEffects = true};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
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
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to @p to and returns it.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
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

int inZone(Server_Player *p, const char *z, const QString &name)
{
    int n = 0;
    for (Server_Card *c : p->getZones().value(z)->getCards()) {
        n += c->getName() == name;
    }
    return n;
}

QList<int> ids(Server_Player *p, const char *z)
{
    QList<int> out;
    for (Server_Card *c : p->getZones().value(z)->getCards()) {
        out.append(c->getId());
    }
    return out;
}

/// Answers the pending prompt with option @p index (-1: the option labelled yes / the first one) from @p who.
Response::ResponseCode answer(Server_Game *game, Server_Player *who, int index)
{
    Command_PromptResponse cmd;
    cmd.set_prompt_id(game->getPendingResolve()->promptId);
    cmd.add_option(index);
    ResponseContainer rc(0);
    GameEventStorage ges;
    return who->cmdPromptResponse(cmd, rc, ges);
}

TEST(OathOfLiegesSupport, TheCardIsSupported)
{
    const rules::FaceSupport s =
        rules::checkSupport(rules::CardScript::parse(QString::fromLatin1(kScripts[2][1])).faces[0]);
    ASSERT_FALSE(s.abilities.isEmpty());
    for (const auto &a : s.abilities) {
        EXPECT_TRUE(a.supported) << a.reasons.join(",").toStdString();
    }
}

/// Oath (player 0's) is out; player 0 has two lands and player 1 none; it is @p active's upkeep.
class OathUpkeepTest : public OathTest
{
protected:
    Server_Card *trigger = nullptr;

    void setUpBoard(int active, int landsOfZero, int landsOfOne)
    {
        startGame();
        put(players[0], "Oath of Lieges", ZoneNames::TABLE);
        for (int i = 0; i < landsOfZero; ++i) {
            put(players[0], "Forest", ZoneNames::TABLE);
        }
        for (int i = 0; i < landsOfOne; ++i) {
            put(players[1], "Forest", ZoneNames::TABLE);
        }
        game->setActivePlayer(players[active]->getPlayerId());
        game->setActivePhase(1);
    }

    /// Resolves the one trigger on the stack (controller resolves it) and returns the response.
    Response::ResponseCode resolveTrigger()
    {
        const QList<Server_Card *> stack = zone(players[0], ZoneNames::STACK)->getCards();
        EXPECT_EQ(stack.size(), 1);
        if (stack.isEmpty()) {
            return Response::RespInternalError;
        }
        trigger = stack.first();
        GameEventStorage ges;
        return resolve(players[0], trigger, ges);
    }
};

TEST_F(OathUpkeepTest, TheUpkeepPlayerChoosesTheLandRichOpponentAndSearchesTheirOwnLibrary)
{
    setUpBoard(1, 2, 0);
    ASSERT_EQ(resolveTrigger(), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId()) << "the upkeep player is asked";
    const QList<int> before = ids(players[1], ZoneNames::DECK);
    const int forests = inZone(players[1], ZoneNames::DECK, "Forest");
    // answer prompts from the upkeep player until nothing is pending: the first option is yes / the target
    int guard = 0;
    while (game->getPendingResolve() && guard++ < 6) {
        EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());
        ASSERT_EQ(answer(game, players[1], 0), Response::RespOk);
    }
    EXPECT_EQ(inZone(players[1], ZoneNames::TABLE, "Forest"), 1);
    EXPECT_EQ(inZone(players[1], ZoneNames::DECK, "Forest"), forests - 1);
    EXPECT_EQ(inZone(players[0], ZoneNames::TABLE, "Forest"), 2) << "the Oath's controller's board is untouched";
    EXPECT_EQ(ids(players[1], ZoneNames::DECK).size(), before.size() - 1);
    QList<int> rest = before;
    for (int id : ids(players[1], ZoneNames::TABLE)) {
        rest.removeAll(id);
    }
    EXPECT_NE(ids(players[1], ZoneNames::DECK), rest) << "the library was shuffled";
}

TEST_F(OathUpkeepTest, UndoPutsTheLandBackAndRestoresTheLibrary)
{
    setUpBoard(1, 2, 0);
    ASSERT_EQ(resolveTrigger(), Response::RespOk);
    const QList<int> before = ids(players[1], ZoneNames::DECK);
    int guard = 0;
    while (game->getPendingResolve() && guard++ < 6) {
        ASSERT_EQ(answer(game, players[1], 0), Response::RespOk);
    }
    ASSERT_EQ(inZone(players[1], ZoneNames::TABLE, "Forest"), 1);
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(inZone(players[1], ZoneNames::TABLE, "Forest"), 0);
    EXPECT_EQ(ids(players[1], ZoneNames::DECK), before) << "the library order is restored";
}

TEST_F(OathUpkeepTest, SayingNoMovesNothing)
{
    setUpBoard(1, 2, 0);
    ASSERT_EQ(resolveTrigger(), Response::RespOk);
    const QList<int> before = ids(players[1], ZoneNames::DECK);
    int guard = 0;
    while (game->getPendingResolve() && guard++ < 6) {
        const PromptSpec spec = game->getPendingResolve()->spec;
        int pick = 0;
        for (int i = 0; i < spec.options.size(); ++i) {
            if (spec.options[i].label.compare("No", Qt::CaseInsensitive) == 0) {
                pick = i;
            }
        }
        ASSERT_EQ(answer(game, players[1], pick), Response::RespOk);
    }
    EXPECT_EQ(inZone(players[1], ZoneNames::TABLE, "Forest"), 0);
    EXPECT_EQ(ids(players[1], ZoneNames::DECK), before) << "no search, no shuffle";
}

TEST_F(OathUpkeepTest, NoOpponentWithMoreLandsDoesNothing)
{
    setUpBoard(1, 1, 1);
    const QList<int> before = ids(players[1], ZoneNames::DECK);
    const QList<Server_Card *> stack = zone(players[0], ZoneNames::STACK)->getCards();
    if (!stack.isEmpty()) {
        GameEventStorage ges;
        resolve(players[0], stack.first(), ges);
    }
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "nobody is asked";
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().isEmpty()) << "the trigger is removed (CR 603.3d)";
    EXPECT_EQ(inZone(players[1], ZoneNames::TABLE, "Forest"), 1);
    EXPECT_EQ(ids(players[1], ZoneNames::DECK), before);
}

TEST_F(OathUpkeepTest, TheControllersOwnUpkeepFollowsTheSameRules)
{
    setUpBoard(0, 0, 2);
    ASSERT_EQ(resolveTrigger(), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[0]->getPlayerId());
    int guard = 0;
    while (game->getPendingResolve() && guard++ < 6) {
        ASSERT_EQ(answer(game, players[0], 0), Response::RespOk);
    }
    EXPECT_EQ(inZone(players[0], ZoneNames::TABLE, "Forest"), 1);
    EXPECT_EQ(inZone(players[1], ZoneNames::TABLE, "Forest"), 2);
}

} // namespace
