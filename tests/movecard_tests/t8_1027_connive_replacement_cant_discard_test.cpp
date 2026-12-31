/** @file t8_1027_connive_replacement_cant_discard_test.cpp
 *  @brief A "can't discard" static (Mode$ CantDiscard, opposing causes) stops a connive discard and a draw
 *         replacement body discard; the protected player's own effects still discard. Made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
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

RNG_Abstract *rng = nullptr;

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
    {"ogre", "Name:Test Ogre\nManaCost:4 G\nTypes:Creature Ogre\nPT:4/4\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"scheme", "Name:Test Scheme\nManaCost:2 B\nTypes:Instant\nA:SP$ GainLife | Defined$ You | LifeAmount$ 1 | "
               "SubAbility$ DBConnive\nSVar:DBConnive:DB$ Connive | Defined$ Convoked\n"},
    {"ward", "Name:Test Ward\nManaCost:2\nTypes:Enchantment\n"
             "S:Mode$ CantDiscard | ValidPlayer$ You | ValidCause$ SpellAbility.OppCtrl | ForCost$ False | "
             "Description$ Your opponents' effects can't make you discard.\n"},
    {"cantrip", "Name:Test Cantrip\nManaCost:U\nTypes:Sorcery\nA:SP$ Draw | Defined$ You | NumCards$ 1\n"},
    {"waste", "Name:Test Waste\nManaCost:1\nTypes:Sorcery\n"
              "A:SP$ Effect | ReplacementEffects$ DrawReplace\n"
              "SVar:DrawReplace:Event$ Draw | ValidPlayer$ You | ReplaceWith$ WasteCard | Description$ x\n"
              "SVar:WasteCard:DB$ Discard | Defined$ Player.Opponent | NumCards$ 1 | Mode$ TgtChoose | "
              "SubAbility$ ExileEffect\n"
              "SVar:ExileEffect:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 24; ++i) {
        deck.addCard("Test Ogre", "main");
    }
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Forest", "main");
    }
    for (const char *name : {"Test Bear", "Test Scheme", "Test Ward", "Test Cantrip", "Test Waste"}) {
        deck.addCard(name, "main");
    }
    return deck.writeToString_Native().toStdString();
}

class CantDiscardTest : public ::testing::Test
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
        resolveFromUnder(player, cmd.card_id(), ges);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

/// Answers the open question choosing the options that offer the cards with @p ids.
bool answerPendingIds(const PendingResolve *pending,
                      Server_Player *player,
                      ResponseContainer &rc,
                      const QList<int> &ids)
{
    if (!pending) {
        ADD_FAILURE() << "no question is open";
        return false;
    }
    Command_PromptResponse response;
    response.set_prompt_id(pending->promptId);
    for (int id : ids) {
        bool found = false;
        for (int i = 0; i < pending->spec.options.size() && !found; ++i) {
            if (pending->spec.options[i].cardId == id) {
                response.add_option(i);
                found = true;
            }
        }
        if (!found) {
            ADD_FAILURE() << "no option for card " << id;
            return false;
        }
    }
    GameEventStorage next;
    return player->cmdPromptResponse(response, rc, next) == Response::RespOk;
}

class ConniveCantDiscardTest : public CantDiscardTest
{
protected:
    ResponseContainer rc{0};

    int plusCounters(Server_Card *card)
    {
        return card->getCounter(card->counterIdForType(QStringLiteral("P1P1")));
    }

    int size(Server_Player *player, const char *name)
    {
        return zone(player, name)->getCards().size();
    }

    /// A Scheme cast by player 0 that `subject` convoked, whoever controls it.
    Server_Card *convokedSpell(Server_Card *subject)
    {
        Server_Card *spell = put(players[0], "Test Scheme", ZoneNames::STACK);
        RememberedObject o;
        o.card = subject;
        o.cardId = subject->getId();
        o.zone = ZoneNames::TABLE;
        o.zoneChanges = subject->getZoneChanges();
        o.object = subject;
        o.recorded = true;
        spell->setConvoked(1, {o});
        return spell;
    }
};

/// An opponent's connive of the protected player's creature draws but cannot make them discard; undo restores it.
TEST_F(ConniveCantDiscardTest, AnOpposingConniveDrawsButTheProtectedPlayerKeepsTheirHand)
{
    startGame();
    put(players[1], "Test Ward");
    Server_Card *ogre = put(players[1], "Test Ogre");
    put(players[1], "Forest", ZoneNames::HAND);
    Server_Card *spell = convokedSpell(ogre);
    const int hand = size(players[1], ZoneNames::HAND);
    const int grave = size(players[1], ZoneNames::GRAVE);
    const int deck = size(players[1], ZoneNames::DECK);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "no discard question is asked";
    EXPECT_EQ(size(players[1], ZoneNames::HAND), hand + 1) << "the creature still draws";
    EXPECT_EQ(size(players[1], ZoneNames::GRAVE), grave) << "nothing is discarded";
    EXPECT_EQ(plusCounters(ogre), 0);

    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(size(players[1], ZoneNames::HAND), hand);
    EXPECT_EQ(size(players[1], ZoneNames::DECK), deck);
    EXPECT_EQ(size(players[1], ZoneNames::GRAVE), grave);
}

/// The protected player's own connive still discards.
TEST_F(ConniveCantDiscardTest, TheProtectedPlayersOwnConniveStillDiscards)
{
    startGame();
    put(players[0], "Test Ward");
    Server_Card *ogre = put(players[0], "Test Ogre");
    Server_Card *forest = put(players[0], "Forest", ZoneNames::HAND);
    Server_Card *spell = convokedSpell(ogre);
    const int grave = size(players[0], ZoneNames::GRAVE);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr) << "the discard is asked";
    ASSERT_TRUE(answerPendingIds(pending, players[0], rc, {forest->getId()}));
    EXPECT_EQ(size(players[0], ZoneNames::GRAVE), grave + 2) << "the spell and the discarded card";
}

/// A draw replacement body that makes each opponent discard skips the protected opponent.
TEST_F(ConniveCantDiscardTest, ADrawReplacementBodyDiscardSkipsTheProtectedPlayer)
{
    startGame();
    put(players[1], "Test Ward");
    Server_Card *waste = put(players[0], "Test Waste", ZoneNames::STACK);
    Server_Card *cantrip = put(players[0], "Test Cantrip", ZoneNames::STACK);
    put(players[1], "Forest", ZoneNames::HAND);
    put(players[2], "Forest", ZoneNames::HAND);
    const int hand1 = size(players[1], ZoneNames::HAND);
    const int hand2 = size(players[2], ZoneNames::HAND);
    const int grave1 = size(players[1], ZoneNames::GRAVE);

    GameEventStorage cast;
    ASSERT_EQ(resolve(players[0], waste, cast), Response::RespOk);
    GameEventStorage draw;
    ASSERT_EQ(resolve(players[0], cantrip, draw), Response::RespOk);
    EXPECT_EQ(size(players[1], ZoneNames::HAND), hand1) << "the protected opponent discards nothing";
    EXPECT_EQ(size(players[1], ZoneNames::GRAVE), grave1);
    EXPECT_EQ(size(players[2], ZoneNames::HAND), hand2 - 1) << "the other opponent still discards";

    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(size(players[1], ZoneNames::HAND), hand1);
    EXPECT_EQ(size(players[2], ZoneNames::HAND), hand2);
}

} // namespace
