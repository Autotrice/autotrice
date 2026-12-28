/** @file earthbend_permanent_creature_test.cpp
 *  @brief W11: `SP$ PermanentCreature` (a creature spell with an additional cost) enters on Resolve, and `Earthbend`
 *         animates a land, puts counters on it and returns it tapped when it dies. Scripts are made-up cards.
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
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_state_changed.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/server_message.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>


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

const char *kCaller = R"(Name:Test Caller
ManaCost:2 G
Types:Creature Beast
PT:4/4
A:SP$ PermanentCreature | Cost$ 2 G Sac<1/Creature>
)";
const char *kBend = R"(Name:Test Bend
ManaCost:2 G
Types:Sorcery
A:SP$ Earthbend | Num$ 3 | SpellDescription$ Earthbend 3.
)";

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Caller", "Test Bend"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class EarthbendPermanentCreatureTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        server.library.addScript("caller", kCaller);
        server.library.addScript("bend", kBend);
        server.library.addScript("forest", "Name:Forest\nTypes:Basic Land Forest\n");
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

    void startGame(bool automate = true)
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

    /// Moves the first card called @p name from the library to @p to and returns it.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *dest = player->getZones().value(to);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                const QList<Server_Card *> before = dest->getCards();
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, dest, 0, 0), Response::RespOk);
                for (Server_Card *moved : dest->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_ArrowTarget *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        if (const auto *card = dynamic_cast<Server_Card *>(target)) {
            cmd.set_target_player_id(card->getZone()->getPlayer()->getPlayerId());
            cmd.set_target_zone(card->getZone()->getName().toStdString());
            cmd.set_target_card_id(card->getId());
        } else {
            cmd.set_target_player_id(dynamic_cast<Server_Player *>(target)->getPlayerId());
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static Server_CardZone *zone(Server_Player *p, const char *name)
    {
        return p->getZones().value(name);
    }

    const rules::CardFace &face(const QString &name) const
    {
        const auto lookup = server.library.find(name);
        EXPECT_TRUE(lookup);
        return lookup.script->faces[lookup.face];
    }
};

TEST_F(EarthbendPermanentCreatureTest, BothShapesAreSupported)
{
    for (const char *name : {"Test Caller", "Test Bend"}) {
        const rules::FaceSupport support = rules::checkSupport(face(name));
        ASSERT_EQ(support.abilities.size(), 1) << name;
        EXPECT_TRUE(support.abilities.first().reasons.isEmpty())
            << name << ": " << support.abilities.first().reasons.join(", ").toStdString();
    }
}

TEST_F(EarthbendPermanentCreatureTest, PermanentCreatureEntersAndUndoPutsItBack)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Caller", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int id = spell->getId();
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_NE(zone(players[0], ZoneNames::TABLE)->getCard(id), nullptr);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 0);

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 0);
}

TEST_F(EarthbendPermanentCreatureTest, EarthbendMakesALandACreatureWithCounters)
{
    startGame();
    Server_Card *land = put(players[0], "Forest", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Bend", ZoneNames::STACK);
    ASSERT_NE(land, nullptr);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(arrow(players[0], spell, land), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(land->getCounters().values(), QList<int>{3});
    GameEventStorage recompute;
    game->recomputeStatics(recompute);
    EXPECT_EQ(land->getPT(), QString("3/3"));

    // It dies: the delayed trigger is offered, and resolving it returns the land tapped.
    CardToMove move;
    move.set_card_id(land->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::TABLE), {&move}, zone(players[0], ZoneNames::GRAVE),
                                   0, 0),
              Response::RespOk);
    game->offerTriggers(ges);
    Server_Card *offered = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
        if (card->isOfferedTrigger()) {
            offered = card;
        }
    }
    ASSERT_NE(offered, nullptr);
    ASSERT_EQ(resolve(players[0], offered), Response::RespOk);
    Server_Card *returned = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
        returned = card;
    }
    ASSERT_NE(returned, nullptr);
    EXPECT_EQ(returned->getName(), QString("Forest"));
    EXPECT_TRUE(returned->getTapped());
}

TEST_F(EarthbendPermanentCreatureTest, AnExiledEarthbentLandReturnsToo)
{
    startGame();
    Server_Card *land = put(players[0], "Forest", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Bend", ZoneNames::STACK);
    ASSERT_NE(land, nullptr);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(arrow(players[0], spell, land), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    // It is exiled: the delayed trigger is offered, and resolving it returns the land tapped.
    CardToMove move;
    move.set_card_id(land->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::TABLE), {&move}, zone(players[0], ZoneNames::EXILE),
                                   0, 0),
              Response::RespOk);
    game->offerTriggers(ges);
    Server_Card *offered = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
        if (card->isOfferedTrigger()) {
            offered = card;
        }
    }
    ASSERT_NE(offered, nullptr);
    ASSERT_EQ(resolve(players[0], offered), Response::RespOk);
    Server_Card *returned = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
        returned = card;
    }
    ASSERT_NE(returned, nullptr);
    EXPECT_EQ(returned->getName(), QString("Forest"));
    EXPECT_TRUE(returned->getTapped());
}

} // namespace
