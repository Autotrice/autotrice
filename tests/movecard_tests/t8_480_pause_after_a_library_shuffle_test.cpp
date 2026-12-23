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
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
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
    // #2790: spells that move themselves in a link behind the pause.
    // Time Reversal's lines.
    {"reversal", "Name:Test Reversal\nManaCost:3 U U\nTypes:Sorcery\n"
                 "A:SP$ ChangeZoneAll | ChangeType$ Card | Origin$ Hand,Graveyard | Destination$ Library | "
                 "Shuffle$ True | UseAllOriginZones$ True | SubAbility$ DBDraw\n"
                 "SVar:DBDraw:DB$ Draw | NumCards$ 7 | Defined$ Player | SubAbility$ DBChange\n"
                 "SVar:DBChange:DB$ ChangeZone | Origin$ Stack | Destination$ Exile\n"},
    // Green Sun's Zenith's lines, without the X.
    {"zenith", "Name:Test Zenith\nManaCost:1 G\nTypes:Sorcery\n"
               "A:SP$ ChangeZone | Origin$ Library | Destination$ Battlefield | ChangeType$ Creature | ChangeNum$ 1 | "
               "SubAbility$ DBShuffle\n"
               "SVar:DBShuffle:DB$ ChangeZone | Origin$ Stack | Destination$ Library | Shuffle$ True | "
               "Defined$ Parent\n"},
    {"tuck", "Name:Test Tuck\nManaCost:1 U\nTypes:Sorcery\n"
             "A:SP$ ChangeZoneAll | ChangeType$ Card.YouOwn | Origin$ Graveyard | Destination$ Library | "
             "Shuffle$ True | SubAbility$ DBMill\n"
             "SVar:DBMill:DB$ Mill | Defined$ You | NumCards$ 2 | SubAbility$ DBShuffle\n"
             "SVar:DBShuffle:DB$ ChangeZone | Origin$ Stack | Destination$ Library | Shuffle$ True | "
             "Defined$ Parent\n"},
    // The pause asks for a discard, then the spell exiles itself with counters.
    {"choice", "Name:Test Choice\nManaCost:1 U\nTypes:Sorcery\n"
               "A:SP$ GainLife | LifeAmount$ 2 | SubAbility$ DBDiscard\n"
               "SVar:DBDiscard:DB$ Discard | Defined$ You | NumCards$ 1 | Mode$ TgtChoose | SubAbility$ DBExile\n"
               "SVar:DBExile:DB$ ChangeZone | Origin$ Stack | Destination$ Exile | WithCountersType$ TIME | "
               "WithCountersAmount$ 3\n"},
    // The same, but the spell returns to its owner's hand.
    {"pulse", "Name:Test Pulse\nManaCost:1 U\nTypes:Sorcery\n"
              "A:SP$ GainLife | LifeAmount$ 2 | SubAbility$ DBDiscard\n"
              "SVar:DBDiscard:DB$ Discard | Defined$ You | NumCards$ 1 | Mode$ TgtChoose | SubAbility$ DBReturn\n"
              "SVar:DBReturn:DB$ ChangeZone | Defined$ Parent | Origin$ Stack | Destination$ Hand\n"},
    // The pause waits for a token a later link reads.
    {"tokens", "Name:Test Tokens\nManaCost:1 G\nTypes:Sorcery\n"
               "A:SP$ Token | TokenScript$ g_1_1_snake_test | TokenAmount$ 1 | TokenOwner$ You | "
               "RememberTokens$ True | SubAbility$ DBCounter\n"
               "SVar:DBCounter:DB$ PutCounter | Defined$ Remembered | CounterType$ P1P1 | CounterNum$ 1 | "
               "SubAbility$ DBShuffle\n"
               "SVar:DBShuffle:DB$ ChangeZone | Origin$ Stack | Destination$ Library | Shuffle$ True | "
               "Defined$ Parent\n"},
    // The pause waits for remembered cards to reach the graveyard (#2776).
    {"counted", "Name:Test Counted\nManaCost:1 U\nTypes:Sorcery\n"
                "A:SP$ Mill | NumCards$ 3 | Defined$ You | RememberMilled$ True | SubAbility$ DBDraw\n"
                "SVar:DBDraw:DB$ Draw | Defined$ You | NumCards$ X | SubAbility$ DBExile\n"
                "SVar:DBExile:DB$ ChangeZone | Origin$ Stack | Destination$ Exile\n"
                "SVar:X:Remembered$Valid Card.inZoneGraveyard\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Spiral", "Test Spiral Opp", "Test Mill Wave"}) {
        for (int i = 0; i < 8; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (const char *name :
         {"Test Reversal", "Test Zenith", "Test Tuck", "Test Choice", "Test Pulse", "Test Tokens", "Test Counted"}) {
        deck.addCard(name, "main");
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
        server.library.addTokenScript(
            "g_1_1_snake_test", "Name:Snake Token\nManaCost:no cost\nTypes:Creature Snake\nPT:1/1\nColors:green\n");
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

    /// Puts @p name on the stack from the first player's hand (a spell cast from elsewhere can't always move itself),
    /// with two more cards left in that hand and one in the next player's.
    Server_Card *castFromHand(const QString &name)
    {
        put(players[0], name, ZoneNames::HAND);
        Server_Card *spell = put(players[0], name, ZoneNames::STACK);
        for (Server_Player *player : {players[0], players[0], players[1]}) {
            takeFromLibrary(player);
        }
        return spell;
    }

    /// Moves the top card of @p player's library to their hand.
    static void takeFromLibrary(Server_Player *player)
    {
        CardToMove move;
        move.set_card_id(0);
        GameEventStorage ges;
        EXPECT_EQ(player->moveCard(ges, zone(player, ZoneNames::DECK), {&move}, zone(player, ZoneNames::HAND), 0, 0),
                  Response::RespOk);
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

    /// Answers the open question with its first option.
    Response::ResponseCode answerFirst(Server_Player *player)
    {
        const PendingResolve *pending = game->getPendingResolve();
        if (!pending || pending->spec.options.isEmpty()) {
            ADD_FAILURE() << "no question is open";
            return Response::RespContextError;
        }
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(pending->promptId);
        cmd->add_option(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->processGameCommand(command, rc, ges);
    }

    /// Where every player's cards are: libraries in order, hands and graveyards as sets. By card, not by id: a card
    /// that goes through a library may come back with a new one.
    struct Cards
    {
        QList<QList<Server_Card *>> libraries;
        QList<QSet<Server_Card *>> hands;
        QList<QSet<Server_Card *>> graves;
        bool operator==(const Cards &) const = default;
    };

    Cards cardsNow() const
    {
        const auto asSet = [](const QList<Server_Card *> &list) {
            return QSet<Server_Card *>(list.cbegin(), list.cend());
        };
        Cards out;
        for (Server_Player *player : players) {
            out.libraries.append(zone(player, ZoneNames::DECK)->getCards());
            out.hands.append(asSet(zone(player, ZoneNames::HAND)->getCards()));
            out.graves.append(asSet(zone(player, ZoneNames::GRAVE)->getCards()));
        }
        return out;
    }

    static bool holds(Server_Player *player, const char *zoneName, Server_Card *card)
    {
        return zone(player, zoneName)->getCards().contains(card);
    }

    /// Undoes the last resolve and checks that @p spell is on the stack again and every card is back where it was.
    void expectUndoRestores(const Cards &before, Server_Card *spell)
    {
        GameEventStorage ges;
        ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk) << undoRefusal(ges).toStdString();
        EXPECT_TRUE(holds(players[0], ZoneNames::STACK, spell)) << "the spell is back on the stack";
        const Cards after = cardsNow();
        for (int i = 0; i < 3; ++i) {
            EXPECT_TRUE(after.libraries[i] == before.libraries[i]) << "library of player " << i;
            EXPECT_TRUE(after.hands[i] == before.hands[i]) << "hand of player " << i;
            EXPECT_TRUE(after.graves[i] == before.graves[i]) << "graveyard of player " << i;
        }
        EXPECT_FALSE(game->hasResolveHistory()) << "the whole spell was one undo unit";
    }

    /// Why an undo was refused, from whichever notice says so.
    static QString undoRefusal(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            if (item->getGameEvent().HasExtension(Event_GameLogNotice::ext)) {
                return QString::fromStdString(item->getGameEvent().GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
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
    const Cards before = cardsNow();
    const QList<Server_Card *> library = before.libraries[0];
    ASSERT_GE(library.size(), 6);
    const QSet<Server_Card *> first(library.cbegin(), library.cbegin() + 3);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusal(ges).toStdString();
    // The three milled cards are in the graveyard by the time it is shuffled in, so they go back on top of the library
    // before the shuffle. QuietRng's shuffle then moves the top card to the bottom and every other card up by one: the
    // second mill takes two of those three and the fourth card.
    QSet<Server_Card *> grave = cardsNow().graves[0];
    EXPECT_TRUE(grave.remove(spell)) << "the spell is in the graveyard";
    EXPECT_EQ(grave.size(), 3) << "the first three milled cards were shuffled in, and three more were milled";
    EXPECT_TRUE(grave.contains(library[3]));
    EXPECT_EQ((grave & first).size(), 2);
    const QList<Server_Card *> left = zone(players[0], ZoneNames::DECK)->getCards();
    EXPECT_EQ(left.size(), library.size() - 3);
    EXPECT_TRUE(first.contains(left.last())) << "the third of them is still in the library";
    expectUndoRestores(before, spell);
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

// #2790: Time Reversal exiles itself in a link behind the pause.
TEST_F(T8480PauseAfterALibraryShuffleTest, SelfExileBehindTheShufflePauseExilesTheSpell)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::GRAVE);
    put(players[1], "Test Bear", ZoneNames::GRAVE);
    Server_Card *spell = castFromHand("Test Reversal");
    const Cards before = cardsNow();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusal(ges).toStdString();
    EXPECT_TRUE(holds(players[0], ZoneNames::EXILE, spell)) << "the spell exiles itself";
    for (Server_Player *player : players) {
        EXPECT_EQ(zone(player, ZoneNames::HAND)->getCards().size(), 7);
        EXPECT_TRUE(zone(player, ZoneNames::GRAVE)->getCards().isEmpty());
    }
    expectUndoRestores(before, spell);
    EXPECT_FALSE(holds(players[0], ZoneNames::EXILE, spell));
}

// #2790: Green Sun's Zenith shuffles itself into the library after the search shuffled it.
TEST_F(T8480PauseAfterALibraryShuffleTest, SpellThatShufflesItselfInAfterASearchCanBeUndone)
{
    startGame();
    Server_Card *spell = castFromHand("Test Zenith");
    const Cards before = cardsNow();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusal(ges).toStdString();
    ASSERT_EQ(answerFirst(players[0]), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 1) << "the creature was found";
    EXPECT_TRUE(holds(players[0], ZoneNames::DECK, spell));
    expectUndoRestores(before, spell);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().isEmpty());
}

// The spell is placed by the resumed part here: the mill has to wait for the first shuffle.
TEST_F(T8480PauseAfterALibraryShuffleTest, SpellThatShufflesItselfInBehindThePauseCanBeUndone)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::GRAVE);
    Server_Card *spell = castFromHand("Test Tuck");
    const Cards before = cardsNow();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusal(ges).toStdString();
    EXPECT_TRUE(holds(players[0], ZoneNames::DECK, spell));
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 2);
    expectUndoRestores(before, spell);
}

// An undo that can't find the spell in the library any more is still refused, and changes nothing.
TEST_F(T8480PauseAfterALibraryShuffleTest, UndoIsRefusedOnceTheShuffledInSpellHasLeftTheLibrary)
{
    startGame();
    Server_Card *spell = castFromHand("Test Tuck");
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusal(ges).toStdString();
    const int at = int(zone(players[0], ZoneNames::DECK)->getCards().indexOf(spell));
    ASSERT_GE(at, 0);
    CardToMove move;
    move.set_card_id(at);
    GameEventStorage moveGes;
    ASSERT_EQ(players[0]->moveCard(moveGes, zone(players[0], ZoneNames::DECK), {&move},
                                   zone(players[0], ZoneNames::HAND), 0, 0),
              Response::RespOk);
    const Cards before = cardsNow();
    GameEventStorage undoGes;
    EXPECT_NE(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_TRUE(cardsNow() == before);
}

// The same two moves behind the older pauses: a choice, a token, and cards counted where they landed.
TEST_F(T8480PauseAfterALibraryShuffleTest, SelfExileBehindAChoiceKeepsItsCounters)
{
    startGame();
    Server_Card *spell = castFromHand("Test Choice");
    const Cards before = cardsNow();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusal(ges).toStdString();
    ASSERT_EQ(answerFirst(players[0]), Response::RespOk);
    ASSERT_TRUE(holds(players[0], ZoneNames::EXILE, spell));
    int counters = 0;
    for (int value : spell->getCounters()) {
        counters += value;
    }
    EXPECT_EQ(counters, 3) << "it is exiled with three time counters";
    expectUndoRestores(before, spell);
}

TEST_F(T8480PauseAfterALibraryShuffleTest, ReturnToHandBehindAChoiceCanBeUndone)
{
    startGame();
    Server_Card *spell = castFromHand("Test Pulse");
    const Cards before = cardsNow();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusal(ges).toStdString();
    ASSERT_EQ(answerFirst(players[0]), Response::RespOk);
    EXPECT_TRUE(holds(players[0], ZoneNames::HAND, spell));
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1) << "only the discarded card";
    expectUndoRestores(before, spell);
}

TEST_F(T8480PauseAfterALibraryShuffleTest, SpellThatShufflesItselfInBehindATokenPauseCanBeUndone)
{
    startGame();
    Server_Card *spell = castFromHand("Test Tokens");
    const Cards before = cardsNow();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusal(ges).toStdString();
    const QList<Server_Card *> table = zone(players[0], ZoneNames::TABLE)->getCards();
    ASSERT_EQ(table.size(), 1);
    EXPECT_FALSE(table.first()->getCounters().isEmpty()) << "the later link found the token";
    EXPECT_TRUE(holds(players[0], ZoneNames::DECK, spell));
    expectUndoRestores(before, spell);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().isEmpty());
}

TEST_F(T8480PauseAfterALibraryShuffleTest, SelfExileBehindACountOfRememberedCardsExilesTheSpell)
{
    startGame();
    Server_Card *spell = castFromHand("Test Counted");
    const Cards before = cardsNow();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusal(ges).toStdString();
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 3) << "only the milled cards";
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), before.hands[0].size() + 3);
    EXPECT_TRUE(holds(players[0], ZoneNames::EXILE, spell));
    expectUndoRestores(before, spell);
}

} // namespace
