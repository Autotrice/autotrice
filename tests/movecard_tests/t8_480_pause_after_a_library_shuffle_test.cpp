/** @file t8_480_pause_after_a_library_shuffle_test.cpp
 *  @brief t8-480-pause-after-a-library-shuffle: a link that reads a library is planned after an earlier link of the
 *         same resolve shuffled one (the ChangeZoneAll "shuffle your graveyard into your library, then mill" shape).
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
#include <QSet>
#include <QString>
#include <algorithm>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_shuffle.pb.h>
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

/// Picks the lowest candidate, as the server's Fisher-Yates shuffle calls rand(start, i).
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
    // Psychic Spiral's shape: shuffle your graveyard into your library, remembering the cards, then mill that many.
    {"spiral",
     "Name:Test Spiral\nManaCost:4 U U\nTypes:Sorcery\n"
     "A:SP$ ChangeZoneAll | ChangeType$ Card.YouOwn | Origin$ Graveyard | Destination$ Library | Shuffle$ True "
     "| RememberChanged$ True | SubAbility$ DBMill\n"
     "SVar:DBMill:DB$ Mill | Defined$ You | NumCards$ X\n"
     "SVar:X:Remembered$Amount\n"},
    {"spiralopp", "Name:Test Spiral Opp\nManaCost:4 U U\nTypes:Sorcery\n"
                  "A:SP$ ChangeZoneAll | ChangeType$ Card.YouOwn | Origin$ Graveyard | Destination$ Library | "
                  "Shuffle$ True | RememberChanged$ True | SubAbility$ DBMill\n"
                  "SVar:DBMill:DB$ Mill | Defined$ Targeted | ValidTgts$ Player | NumCards$ X\n"
                  "SVar:X:Remembered$Amount\n"},
    // A mill before the shuffle must not offset the mill after it: the resumed segment starts from the new top.
    {"millwave", "Name:Test Mill Wave\nManaCost:2 U\nTypes:Sorcery\n"
                 "A:SP$ Mill | Defined$ You | NumCards$ 3 | SubAbility$ DBMove\n"
                 "SVar:DBMove:DB$ ChangeZoneAll | ChangeType$ Card.YouOwn | Origin$ Graveyard | Destination$ Library | "
                 "Shuffle$ True | SubAbility$ DBMill2\n"
                 "SVar:DBMill2:DB$ Mill | Defined$ You | NumCards$ 3\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Spiral", "Test Spiral Opp", "Test Mill Wave"}) {
        for (int i = 0; i < 8; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8480PauseAfterALibraryShuffleTest : public ::testing::Test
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

    /// @p player draws an arrow from @p spell on the stack to @p target, a player.
    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_Player *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getPlayerId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static QList<int> ids(Server_Player *player, const char *zoneName)
    {
        QList<int> out;
        for (const Server_Card *card : zone(player, zoneName)->getCards()) {
            out.append(card->getId());
        }
        return out;
    }

    static QSet<int> idSet(Server_Player *player, const char *zoneName)
    {
        QSet<int> out;
        for (int id : ids(player, zoneName)) {
            out.insert(id);
        }
        return out;
    }

    /// The order Server_CardZone::shuffle() leaves @p cards in with QuietRng (rand(start, i) = start, start = 0).
    static QList<int> shuffledOrder(const QList<int> &cards)
    {
        QList<int> out = cards;
        for (int i = out.size() - 1; i > 0; --i) {
            out.swapItemsAt(0, i);
        }
        return out;
    }

    static QString refusal(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                const Event_GameLogNotice notice = event.GetExtension(Event_GameLogNotice::ext);
                if (notice.notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                    return QString::fromStdString(notice.reason());
                }
            }
        }
        return {};
    }
};

// The support side: a ChangeZoneAll that shuffles the library may be followed by a Mill (the resolver pauses, so
// the Mill is planned on the shuffled library), but not by the other library readers.
TEST_F(T8480PauseAfterALibraryShuffleTest, ShuffleBeforeMillIsSupported)
{
    const QString text =
        QStringLiteral("Name:Test\nManaCost:4 U U\nTypes:Sorcery\n"
                       "A:SP$ ChangeZoneAll | ChangeType$ Card.YouOwn | Origin$ Graveyard | Destination$ Library | "
                       "Shuffle$ True | RememberChanged$ True | SubAbility$ DBMill\n"
                       "SVar:DBMill:DB$ Mill | Defined$ You | NumCards$ X\nSVar:X:Remembered$Amount\n");
    const rules::FaceSupport s = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_TRUE(s.abilities[0].supported);
}

TEST_F(T8480PauseAfterALibraryShuffleTest, ShuffleBeforeOtherLibraryReadersStaysManual)
{
    const auto supported = [](const char *next) {
        const QString text =
            QStringLiteral("Name:Test\nManaCost:4 U U\nTypes:Sorcery\n"
                           "A:SP$ ChangeZoneAll | ChangeType$ Card.YouOwn | Origin$ Graveyard | Destination$ Library "
                           "| Shuffle$ True | SubAbility$ DBNext\nSVar:DBNext:") +
            QString::fromLatin1(next) + QLatin1Char('\n');
        const rules::FaceSupport s = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
        return s.abilities.size() == 1 && s.abilities[0].supported;
    };
    EXPECT_FALSE(supported("DB$ Dig | DigNum$ 2")) << "the pause does not accept Dig yet";
    EXPECT_FALSE(supported("DB$ DigUntil | Valid$ Card.Land")) << "the pause does not accept DigUntil yet";
    EXPECT_FALSE(supported("DB$ Play | Defined$ You")) << "the pause does not accept Play yet";
}

// The pause itself: the mill takes the top of the library as the shuffle leaves it, not as it was planned before it.
TEST_F(T8480PauseAfterALibraryShuffleTest, MillYouTakesFromTheShuffledOrder)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::GRAVE);
    put(players[0], "Test Bear", ZoneNames::GRAVE);
    Server_Card *spell = put(players[0], "Test Spiral", ZoneNames::STACK);
    const int spellId = spell->getId();
    const QList<int> libraryBefore = ids(players[0], ZoneNames::DECK);
    QList<int> moved = ids(players[0], ZoneNames::GRAVE);
    ASSERT_EQ(moved.size(), 2);
    // The move puts each card on top of the library, so the last moved card is the top one when the shuffle starts.
    std::reverse(moved.begin(), moved.end());
    const QList<int> expectedLibrary = shuffledOrder(moved + libraryBefore);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusal(ges).toStdString();
    QList<int> grave = ids(players[0], ZoneNames::GRAVE);
    grave.removeAll(spellId);
    EXPECT_EQ(QSet<int>(grave.cbegin(), grave.cend()),
              QSet<int>(expectedLibrary.cbegin(), expectedLibrary.cbegin() + moved.size()))
        << "the two mills come off the top of the shuffled library";
    EXPECT_EQ(ids(players[0], ZoneNames::DECK), expectedLibrary.mid(moved.size()));
}

TEST_F(T8480PauseAfterALibraryShuffleTest, MillTargetedOpponentTakesTheirTopCards)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::GRAVE);
    put(players[0], "Test Bear", ZoneNames::GRAVE);
    const QList<int> theirLibrary = ids(players[1], ZoneNames::DECK);
    Server_Card *spell = put(players[0], "Test Spiral Opp", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusal(ges).toStdString();
    EXPECT_EQ(idSet(players[1], ZoneNames::GRAVE), QSet<int>(theirLibrary.cbegin(), theirLibrary.cbegin() + 2))
        << "the target chosen before the pause is still the milled player";
    EXPECT_EQ(ids(players[1], ZoneNames::DECK), theirLibrary.mid(2)) << "their library was not shuffled";
}

TEST_F(T8480PauseAfterALibraryShuffleTest, SecondMillAfterTheShuffleStartsAtTheNewTop)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Mill Wave", ZoneNames::STACK);
    const int spellId = spell->getId();
    const QList<int> libraryBefore = ids(players[0], ZoneNames::DECK);
    ASSERT_GE(libraryBefore.size(), 6);
    // The first mill takes the top three; the ChangeZoneAll then shuffles what is left (the graveyard is planned as
    // empty: the mill has not run when the plan is made).
    const QList<int> expected = shuffledOrder(libraryBefore.mid(3));
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusal(ges).toStdString();
    bool shuffled = false;
    for (const auto *item : ges.getGameEventList()) {
        shuffled = shuffled || item->getGameEvent().HasExtension(Event_Shuffle::ext);
    }
    EXPECT_TRUE(shuffled) << "the ChangeZoneAll shuffled";
    QList<int> grave = ids(players[0], ZoneNames::GRAVE);
    grave.removeAll(spellId);
    QSet<int> milled(grave.cbegin(), grave.cend());
    const QSet<int> first = QSet<int>(libraryBefore.cbegin(), libraryBefore.cbegin() + 3);
    const QSet<int> second = QSet<int>(expected.cbegin(), expected.cbegin() + 3);
    EXPECT_EQ(milled, first | second) << "the second mill starts at the top the shuffle left, not three cards into it";
    EXPECT_EQ(ids(players[0], ZoneNames::DECK), expected.mid(3));
}

TEST_F(T8480PauseAfterALibraryShuffleTest, EmptyGraveyardMillsZero)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Spiral", ZoneNames::STACK);
    const int spellId = spell->getId();
    const QList<int> libraryBefore = ids(players[0], ZoneNames::DECK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusal(ges).toStdString();
    QList<int> grave = ids(players[0], ZoneNames::GRAVE);
    EXPECT_EQ(grave, QList<int>{spellId}) << "only the resolved spell, nothing was milled";
    EXPECT_EQ(ids(players[0], ZoneNames::DECK), shuffledOrder(libraryBefore))
        << "nothing was milled, and the empty graveyard still shuffled the library";
}

TEST_F(T8480PauseAfterALibraryShuffleTest, UndoAcrossThePauseTakesBackTheWholeSpell)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::GRAVE);
    Server_Card *spell = put(players[0], "Test Spiral", ZoneNames::STACK);
    const QList<int> libraryBefore = ids(players[0], ZoneNames::DECK);
    const QList<int> graveBefore = ids(players[0], ZoneNames::GRAVE);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusal(ges).toStdString();
    EXPECT_NE(ids(players[0], ZoneNames::GRAVE), graveBefore) << "the mill ran after the pause";
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(ids(players[0], ZoneNames::DECK), libraryBefore) << "the shuffle and the move are taken back";
    EXPECT_EQ(ids(players[0], ZoneNames::GRAVE), graveBefore);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1) << "the spell is back on the stack";
    EXPECT_FALSE(game->hasResolveHistory()) << "both segments were one undo unit";
}

} // namespace
