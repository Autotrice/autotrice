/** @file t8_327_cast_and_cost_statics_remaining_forms_mayplay_p1_test.cpp
 *  @brief t8-327: MayPlay statics that name the Sideboard zone, `Card.ExiledByYou` and `Card.surveilledThisTurn`.
 * Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/game_state_same.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_mana.h"
#include "game/server_play_permissions.h"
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
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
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
    {"holodeck", "Name:Test Holodeck\nManaCost:1\nTypes:Artifact\nS:Mode$ Continuous | Affected$ Permanent.YouOwn | "
                 "MayPlay$ True | MayPlayLimit$ 1 | EffectZone$ Battlefield | AffectedZone$ Sideboard,Graveyard\n"},
    {"frontier", "Name:Test Frontier\nManaCost:1\nTypes:Artifact\nS:Mode$ Continuous | Affected$ Card | "
                 "MayPlay$ True | EffectZone$ Battlefield | AffectedZone$ Sideboard\n"},
    {"evelyn", "Name:Test Evelyn\nManaCost:1\nTypes:Artifact\nS:Mode$ Continuous | Affected$ Card.ExiledByYou | "
               "AffectedZone$ Exile | MayPlay$ True\n"},
    {"eye", "Name:Test Eye\nManaCost:1\nTypes:Artifact\nS:Mode$ Continuous | Affected$ Card.surveilledThisTurn | "
            "AffectedZone$ Graveyard | MayPlay$ True\n"},
    {"giant", "Name:Test Giant\nManaCost:R R\nTypes:Creature Giant\nPT:4/4\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Holodeck", "Test Evelyn", "Test Eye", "Test Frontier"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 3; ++i) {
        deck.addCard("Test Giant", "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class MayplayP1Test : public ::testing::Test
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
};

static bool permits(Server_Game *game,
                    const rules::CardScriptLibrary &library,
                    int playerId,
                    const Server_Card *card,
                    int ownerId = -1)
{
    for (const serverrules::PlayPermission &p : serverrules::playPermissionsOf(game, library, playerId)) {
        if (p.cardId == card->getId() && p.cardPlayerId == (ownerId < 0 ? playerId : ownerId)) {
            return true;
        }
    }
    return false;
}

// A MayPlay static naming the Sideboard zone lists the cards of the sideboard, and the graveyard in the same list.
TEST_F(MayplayP1Test, SideboardZoneIsListed)
{
    startGame();
    Server_Player *p = players[0];
    game->setActivePhase(3);
    put(p, "Test Holodeck");
    Server_Card *outside = put(p, "Test Giant", ZoneNames::SIDEBOARD);
    Server_Card *inGrave = put(p, "Test Giant", ZoneNames::GRAVE);
    Server_Card *inHand = put(p, "Test Giant", ZoneNames::HAND);
    ASSERT_NE(outside, nullptr);
    ASSERT_EQ(outside->getZone()->getName(), QString(ZoneNames::SIDEBOARD));
    EXPECT_TRUE(permits(game, server.library, p->getPlayerId(), outside));
    EXPECT_TRUE(permits(game, server.library, p->getPlayerId(), inGrave));
    EXPECT_FALSE(permits(game, server.library, p->getPlayerId(), inHand));
    EXPECT_FALSE(permits(game, server.library, players[1]->getPlayerId(), outside));
}

// A sideboard script that omits YouOwn must still not list an opponent's hidden sideboard.
TEST_F(MayplayP1Test, OpponentSideboardIsNotLeaked)
{
    startGame();
    Server_Player *p = players[0];
    game->setActivePhase(3);
    put(p, "Test Frontier");
    Server_Card *theirs = put(players[1], "Test Giant", ZoneNames::SIDEBOARD);
    Server_Card *mine = put(p, "Test Giant", ZoneNames::SIDEBOARD);
    ASSERT_NE(theirs, nullptr);
    EXPECT_FALSE(permits(game, server.library, p->getPlayerId(), theirs, players[1]->getPlayerId()));
    EXPECT_TRUE(permits(game, server.library, p->getPlayerId(), mine));
}

// Eye of Duskmantle omits YouOwn: an opponent's surveilled graveyard card is still not listed.
TEST_F(MayplayP1Test, OpponentSurveilledCardIsNotLeaked)
{
    startGame();
    Server_Player *p = players[0];
    game->setActivePhase(3);
    put(p, "Test Eye");
    Server_Card *theirs = put(players[1], "Test Giant", ZoneNames::GRAVE);
    ASSERT_NE(theirs, nullptr);
    theirs->setSurveilledEpoch(game->getTurnHistoryEpoch());
    EXPECT_FALSE(permits(game, server.library, p->getPlayerId(), theirs, players[1]->getPlayerId()));
}

// Card.ExiledByYou: only a card exiled while an effect of the host's controller resolved is listed.
TEST_F(MayplayP1Test, ExiledByYouNeedsTheExilersRecord)
{
    startGame();
    Server_Player *p = players[0];
    game->setActivePhase(3);
    put(p, "Test Evelyn");
    game->setResolvingControllerId(p->getPlayerId());
    Server_Card *byYou = put(p, "Test Giant", ZoneNames::EXILE);
    game->setResolvingControllerId(players[1]->getPlayerId());
    Server_Card *byOther = put(p, "Test Giant", ZoneNames::EXILE);
    game->setResolvingControllerId(-1);
    Server_Card *byNobody = put(p, "Test Giant", ZoneNames::EXILE);
    ASSERT_NE(byYou, nullptr);
    EXPECT_EQ(byYou->getExiledByPlayerId(), p->getPlayerId());
    EXPECT_TRUE(permits(game, server.library, p->getPlayerId(), byYou));
    EXPECT_FALSE(permits(game, server.library, p->getPlayerId(), byOther));
    EXPECT_FALSE(permits(game, server.library, p->getPlayerId(), byNobody));
    // The record is a property of the object: leaving exile wipes it.
    Server_CardZone *exile = zone(p, ZoneNames::EXILE);
    CardToMove move;
    move.set_card_id(byYou->getId());
    GameEventStorage ges;
    ASSERT_EQ(p->moveCard(ges, exile, {&move}, zone(p, ZoneNames::GRAVE), 0, 0), Response::RespOk);
    EXPECT_EQ(byYou->getExiledByPlayerId(), -1);
}

// Card.surveilledThisTurn: a graveyard card a Surveil put there this turn is listed, until the turn is over.
TEST_F(MayplayP1Test, SurveilledThisTurnIsListedForTheTurn)
{
    startGame();
    Server_Player *p = players[0];
    game->setActivePhase(3);
    put(p, "Test Eye");
    Server_Card *surveilled = put(p, "Test Giant", ZoneNames::GRAVE);
    Server_Card *plain = put(p, "Test Giant", ZoneNames::GRAVE);
    ASSERT_NE(surveilled, nullptr);
    surveilled->setSurveilledEpoch(game->getTurnHistoryEpoch());
    EXPECT_TRUE(permits(game, server.library, p->getPlayerId(), surveilled));
    EXPECT_FALSE(permits(game, server.library, p->getPlayerId(), plain));
    surveilled->setSurveilledEpoch(game->getTurnHistoryEpoch() - 1); // an earlier turn
    EXPECT_FALSE(permits(game, server.library, p->getPlayerId(), surveilled));
}

// Command_MoveCard names a hidden-zone card by position, not id: the cast sources are still noted for it.
TEST_F(MayplayP1Test, SideboardCastSourcesNotedByPosition)
{
    startGame();
    Server_Player *p = players[0];
    game->setActivePhase(3);
    Server_Card *holodeck = put(p, "Test Holodeck");
    put(p, "Test Giant", ZoneNames::SIDEBOARD);
    Server_Card *outside = put(p, "Test Giant", ZoneNames::SIDEBOARD);
    ASSERT_NE(holodeck, nullptr);
    ASSERT_NE(outside, nullptr);
    const int position = zone(p, ZoneNames::SIDEBOARD)->getCards().indexOf(outside);
    ASSERT_GE(position, 0);
    ASSERT_NE(position, outside->getId());

    GameCommand command;
    Command_MoveCard *move = command.MutableExtension(Command_MoveCard::ext);
    move->set_start_player_id(p->getPlayerId());
    move->set_start_zone(ZoneNames::SIDEBOARD);
    move->set_target_player_id(p->getPlayerId());
    move->set_target_zone(ZoneNames::STACK);
    move->mutable_cards_to_move()->add_card()->set_card_id(position);
    serverrules::beginManualPlay(game, p->getPlayerId(), command);

    CardToMove cast;
    cast.set_card_id(position);
    GameEventStorage ges;
    ASSERT_EQ(p->moveCard(ges, zone(p, ZoneNames::SIDEBOARD), {&cast}, zone(p, ZoneNames::STACK), 0, 0),
              Response::RespOk);
    const QList<const Server_Card *> sources = game->getPlayBook().castSourcesOf(outside);
    ASSERT_EQ(sources.size(), 1);
    EXPECT_EQ(sources.first(), holodeck);
}

} // namespace

// The undo comparison sees the two card-state fields this slice adds: a state that differs only in one of them is not
// the same state, so the difference is kept in the undo data.
TEST_F(MayplayP1Test, UndoComparisonSeesExiledByAndSurveilledEpoch)
{
    CardRulesState a;
    CardRulesState b;
    ASSERT_TRUE(gamestate::same(a, b));
    b.exiledByPlayerId = 1;
    EXPECT_FALSE(gamestate::same(a, b));
    b = a;
    b.surveilledEpoch = 3;
    EXPECT_FALSE(gamestate::same(a, b));
}
