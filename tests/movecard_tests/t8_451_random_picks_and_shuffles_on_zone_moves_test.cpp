/** @file t8_451_random_picks_and_shuffles_on_zone_moves_test.cpp
 *  @brief TRAIN-T8-451-RANDOM-PICKS-AND-SHUFFLES-ON-ZONE-MOVES: `AtRandom$ True` on a library search. The server picks
 *         the found cards itself (server RNG, kept on the spell), asks nobody, honours `NoShuffle$ True`, and the undo
 *         puts the library back. Made-up scripts only.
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
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

/// Every roll is its minimum: the random pick keeps the library order, and a shuffle is a fixed permutation.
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
    // Like Geist of Regret: a random instant/sorcery milled into the graveyard, no shuffle.
    {"mill",
     "Name:Test Random Mill\nManaCost:B\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Library | Destination$ "
     "Graveyard | ChangeType$ Creature | ChangeNum$ 1 | Hidden$ True | AtRandom$ True | NoShuffle$ True | Mandatory$ "
     "True | NoLooking$ True\n"},
    // Like Higure, the Still Wind Avatar: a random creature from the library into the hand, then the search shuffles.
    {"tutor",
     "Name:Test Random Tutor\nManaCost:B\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Library | Destination$ Hand | "
     "ChangeType$ Creature | ChangeNum$ 1 | AtRandom$ True\n"},
    // Like Tezzeret's Reckoning: two random cards exiled and remembered, no shuffle.
    {"exile2",
     "Name:Test Random Exile Two\nManaCost:B\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Library | Destination$ Exile | "
     "ChangeType$ Card | ChangeNum$ 2 | Hidden$ True | AtRandom$ True | NoShuffle$ True | Mandatory$ True | "
     "NoLooking$ True | RememberChanged$ True\n"},
    // Refused by the support check: a random pick has no order for the player to arrange.
    {"reorderRandom",
     "Name:Test Random Reorder\nManaCost:B\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Library | Destination$ Hand | "
     "ChangeType$ Creature | AtRandom$ True | Reorder$ True\n"},
    // Like Call from the Grave: a random creature from a random graveyard onto the battlefield under the caster's
    // control, remembered for the next link.
    {"randomGrave",
     "Name:Test Random Grave\nManaCost:B\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Graveyard | Destination$ "
     "Battlefield | ChangeType$ Creature | ChangeNum$ 1 | Hidden$ True | AtRandom$ True | GainControl$ True | "
     "RememberChanged$ True\n"},
    // Like The Rebellious Intelligence: a wish for a random card of the sideboard.
    {"wish", "Name:Test Random Wish\nManaCost:B\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Sideboard | Destination$ "
             "Hand | ChangeType$ Card.YouOwn | Hidden$ True | AtRandom$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Random Mill", "Test Random Tutor", "Test Random Exile Two", "Test Random Reorder",
                             "Test Random Grave", "Test Random Wish"}) {
        deck.addCard(name, "main");
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8451RandomPicksAndShufflesOnZoneMovesTest : public ::testing::Test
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

    static QList<int> libraryIds(Server_Player *player)
    {
        QList<int> ids;
        for (const Server_Card *card : zone(player, ZoneNames::DECK)->getCards()) {
            ids.append(card->getId());
        }
        return ids;
    }

    static int inZone(Server_Player *player, const char *z, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : zone(player, z)->getCards()) {
            n += card->getName() == name;
        }
        return n;
    }
};

#define CAST(spell, name, p)                                                                                           \
    Server_Card *spell = put(p, name, ZoneNames::STACK);                                                               \
    ASSERT_NE(spell, nullptr)

/// The library without @p moved, in its original order.
QList<int> without(const QList<int> &ids, const QList<int> &moved)
{
    QList<int> out = ids;
    for (int id : moved) {
        out.removeAll(id);
    }
    return out;
}

QList<int> idsOf(const QList<Server_Card *> &cards)
{
    QList<int> ids;
    for (const Server_Card *card : cards) {
        ids.append(card->getId());
    }
    return ids;
}

QString noticeText(const GameEventStorage &ges)
{
    for (const GameEventStorageItem *gec : ges.getGameEventList()) {
        if (gec->getGameEvent().HasExtension(Event_GameLogNotice::ext)) {
            const Event_GameLogNotice &notice = gec->getGameEvent().GetExtension(Event_GameLogNotice::ext);
            return QString::fromStdString(notice.reason().empty() ? notice.card_name() : notice.reason());
        }
    }
    return {};
}

TEST_F(T8451RandomPicksAndShufflesOnZoneMovesTest,
       RandomMillMovesOneCreatureToTheGraveyardWithoutAskingAndUndoPutsItBack)
{
    startGame();
    CAST(spell, "Test Random Mill", players[0]);
    const QList<int> before = libraryIds(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "a random pick asks nobody";
    EXPECT_EQ(inZone(players[0], ZoneNames::GRAVE, "Test Bear"), 1) << "exactly one random creature";
    const QList<int> after = libraryIds(players[0]);
    EXPECT_EQ(after, without(before, idsOf(zone(players[0], ZoneNames::GRAVE)->getCards())))
        << "NoShuffle$ True keeps the library order";
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(inZone(players[0], ZoneNames::GRAVE, "Test Bear"), 0);
    EXPECT_EQ(libraryIds(players[0]), before) << "undo restores the library exactly";
}

TEST_F(T8451RandomPicksAndShufflesOnZoneMovesTest, RandomTutorTakesOneCreatureAndShufflesByDefault)
{
    startGame();
    const int inHand = inZone(players[0], ZoneNames::HAND, "Test Bear");
    CAST(spell, "Test Random Tutor", players[0]);
    const QList<int> before = libraryIds(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(inZone(players[0], ZoneNames::HAND, "Test Bear"), inHand + 1);
    EXPECT_NE(libraryIds(players[0]), without(before, idsOf(zone(players[0], ZoneNames::HAND)->getCards())))
        << "a plain search shuffles";
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(inZone(players[0], ZoneNames::HAND, "Test Bear"), inHand);
    EXPECT_EQ(libraryIds(players[0]), before) << "undo restores the library exactly";
}

TEST_F(T8451RandomPicksAndShufflesOnZoneMovesTest, RandomExileTakesTwoCardsAndUndoReturnsThem)
{
    startGame();
    CAST(spell, "Test Random Exile Two", players[0]);
    const QList<int> before = libraryIds(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 2);
    EXPECT_EQ(libraryIds(players[0]), without(before, idsOf(zone(players[0], ZoneNames::EXILE)->getCards())));
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 0);
    EXPECT_EQ(libraryIds(players[0]), before);
}

TEST_F(T8451RandomPicksAndShufflesOnZoneMovesTest, ARandomGraveyardPickSpansEveryGraveyardAndGainsControlWithUndo)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::GRAVE);
    put(players[1], "Test Bear", ZoneNames::GRAVE);
    const int onBattlefield = inZone(players[0], ZoneNames::TABLE, "Test Bear");
    CAST(spell, "Test Random Grave", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "a random pick asks nobody";
    EXPECT_EQ(inZone(players[0], ZoneNames::TABLE, "Test Bear"), onBattlefield + 1)
        << "the picked creature enters under the caster's control";
    EXPECT_EQ(inZone(players[0], ZoneNames::GRAVE, "Test Bear") + inZone(players[1], ZoneNames::GRAVE, "Test Bear"), 1)
        << "exactly one of the two graveyards lost its creature";
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(inZone(players[0], ZoneNames::GRAVE, "Test Bear"), 1);
    EXPECT_EQ(inZone(players[1], ZoneNames::GRAVE, "Test Bear"), 1);
    EXPECT_EQ(inZone(players[0], ZoneNames::TABLE, "Test Bear"), onBattlefield);
}

TEST_F(T8451RandomPicksAndShufflesOnZoneMovesTest, ARandomWishTakesACardFromTheSideboard)
{
    startGame();
    CardToMove move;
    move.set_card_id(0); // the top of the library
    GameEventStorage toSideboard;
    ASSERT_EQ(players[0]->moveCard(toSideboard, zone(players[0], ZoneNames::DECK), {&move},
                                   zone(players[0], ZoneNames::SIDEBOARD), 0, 0),
              Response::RespOk);
    const int hand = zone(players[0], ZoneNames::HAND)->getCards().size();
    CAST(spell, "Test Random Wish", players[0]);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "a random pick asks nobody";
    EXPECT_EQ(zone(players[0], ZoneNames::SIDEBOARD)->getCards().size(), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), hand + 1);
}

TEST_F(T8451RandomPicksAndShufflesOnZoneMovesTest, ARandomReorderStaysManualAndMovesNothing)
{
    startGame();
    CAST(spell, "Test Random Reorder", players[0]);
    const QList<int> before = libraryIds(players[0]);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_EQ(libraryIds(players[0]), before) << "nothing was moved";
}

namespace
{
bool supported(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:B\nTypes:Sorcery\nA:SP$ ChangeZone | ") +
                         QString::fromLatin1(ability) + QLatin1Char('\n') + QString::fromLatin1(extra);
    const rules::FaceSupport s = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}
} // namespace

TEST(T8451RandomPicksSupport, ARandomLibraryPickIsSupportedWithOrWithoutAShuffle)
{
    EXPECT_TRUE(supported("Origin$ Library | Destination$ Graveyard | ChangeType$ Creature | AtRandom$ True | "
                          "NoShuffle$ True"));
    EXPECT_TRUE(supported("Origin$ Library | Destination$ Hand | ChangeType$ Creature | AtRandom$ True"));
    EXPECT_TRUE(supported("Origin$ Library | Destination$ Exile | ChangeType$ Card | ChangeNum$ 2 | Hidden$ True | "
                          "AtRandom$ True | NoShuffle$ True"));
}

TEST(T8451RandomPicksSupport, ARandomLibraryPickRefusesWhatAPlayerWouldShape)
{
    EXPECT_FALSE(supported("Origin$ Library | Destination$ Hand | ChangeType$ Creature | AtRandom$ Maybe"));
    EXPECT_FALSE(supported("Origin$ Library | Destination$ Hand | ChangeType$ Creature | AtRandom$ True | "
                           "Reorder$ True"));
    EXPECT_FALSE(supported("Origin$ Library | Destination$ Hand | ChangeType$ Creature | AtRandom$ True | "
                           "Chooser$ Opponent"));
    EXPECT_FALSE(supported("Origin$ Library | Destination$ Hand | ChangeType$ Creature | AtRandom$ True | "
                           "AttachedTo$ Self"));
    EXPECT_FALSE(supported("Origin$ Library | Destination$ Hand | ChangeType$ Creature | AtRandom$ True | "
                           "OriginAlternative$ Graveyard"));
}

} // namespace
