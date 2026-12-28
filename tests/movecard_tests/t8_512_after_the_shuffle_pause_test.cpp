/** @file t8_512_after_the_shuffle_pause_test.cpp
 *  @brief t8-512-after-the-shuffle-pause: after a ChangeZoneAll shuffles a library, the resumed part may Dig (exile
 *         the top cards of the shuffled library) and Draw, and RememberChanged$ keeps only the moved cards a
 *         selector matches. Uses made-up scripts only.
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
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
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

// Diminishing Returns' shape: shuffle hand and graveyard into the library, exile the top ten, then each player
// draws up to seven.
const char *kReturnsScript =
    "Name:Test Returns\nManaCost:2 U U\nTypes:Sorcery\n"
    "A:SP$ ChangeZoneAll | ChangeType$ Card | Origin$ Graveyard,Hand | Destination$ Library | Shuffle$ True "
    "| SubAbility$ DBExile | UseAllOriginZones$ True\n"
    "SVar:DBExile:DB$ Dig | Defined$ You | DigNum$ 10 | ChangeNum$ All | DestinationZone$ Exile "
    "| SubAbility$ DBDraw\n"
    "SVar:DBDraw:DB$ Draw | Defined$ Player | NumCards$ 7 | Upto$ True | AILogic$ OptionalDraw\n";

// Collision of Realms' shape: every player shuffles their creatures in, only the non-token ones are remembered, and
// each player who shuffled one reveals until a creature.
const char *kCollisionScript =
    "Name:Test Collision\nManaCost:6 R\nTypes:Sorcery\n"
    "A:SP$ ChangeZoneAll | ChangeType$ Creature | RememberChanged$ Card.!token | Origin$ Battlefield "
    "| Destination$ Library | Shuffle$ True | SubAbility$ DBDigUntil\n"
    "SVar:DBDigUntil:DB$ DigUntil | Defined$ RememberedOwner | Amount$ 1 | Valid$ Creature "
    "| FoundDestination$ Battlefield | RevealedDestination$ Library | RevealedLibraryPosition$ -1 "
    "| RevealRandomOrder$ True | SubAbility$ DBClean\n"
    "SVar:DBClean:DB$ Cleanup | ClearRemembered$ True\n";

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"returns", kReturnsScript},
    {"collision", kCollisionScript},
    {"maker", "Name:Test Maker\nManaCost:1 W\nTypes:Sorcery\nA:SP$ Token | TokenScript$ w_1_1_test\n"},
};

class T8512AfterTheShufflePauseTest : public ::testing::Test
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

    /// @p perPlayer cards for each player: the named spells first, then Test Bears.
    static std::string makeDeck(int perPlayer = 38, int returns = 8, int collision = 8, int maker = 8)
    {
        DeckList deck;
        for (int i = 0; i < returns; ++i) {
            deck.addCard("Test Returns", "main");
        }
        for (int i = 0; i < collision; ++i) {
            deck.addCard("Test Collision", "main");
        }
        for (int i = 0; i < maker; ++i) {
            deck.addCard("Test Maker", "main");
        }
        for (int i = returns + collision + maker; i < perPlayer; ++i) {
            deck.addCard("Test Bear", "main");
        }
        return deck.writeToString_Native().toStdString();
    }

    void startGame(int perPlayer = 38, int returns = 8, int collision = 8, int maker = 8, bool automate = true)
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
            cmd.set_deck(makeDeck(perPlayer, returns, collision, maker));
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

    static Response::ResponseCode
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

    /// Whether a shuffle event was seen in any storage so far (the pause may flush the pre-pause events only when
    /// the resumed segment runs).
    bool sawShuffle = false;

    /// Answers the pending Draw prompt for whichever player it asks, choosing @p amountFor[index].
    /// Returns the index that was asked, or -1 when nothing is pending.
    int answerNextDraw(Server_Player *const (&who)[3], const int (&amountFor)[3])
    {
        if (!game->getPendingResolve()) {
            return -1;
        }
        const int promptId = game->getPendingResolve()->promptId;
        const int responder = game->getPendingResolve()->spec.responderId;
        int index = -1;
        for (int i = 0; i < 3; ++i) {
            if (who[i]->getPlayerId() == responder) {
                index = i;
            }
        }
        if (index < 0) {
            return -1;
        }
        GameEventStorage done;
        EXPECT_EQ(answer(who[index], promptId, {static_cast<unsigned>(amountFor[index])}, done), Response::RespOk);
        sawShuffle = sawShuffle || shuffled(done);
        return index;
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

    static QString refusal(const GameEventStorage &ges)
    {
        QString partial;
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                const Event_GameLogNotice notice = event.GetExtension(Event_GameLogNotice::ext);
                if (notice.notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                    return QString::fromStdString(notice.reason());
                }
                if (notice.notice_type() == Event_GameLogNotice::CARD_PARTIALLY_RESOLVED) {
                    partial = QString::fromStdString(notice.reason());
                }
            }
        }
        return partial;
    }

    static bool shuffled(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            if (item->getGameEvent().HasExtension(Event_Shuffle::ext)) {
                return true;
            }
        }
        return false;
    }
};

// The support side: a ChangeZoneAll that shuffles the library may be followed by a Dig (the resolver pauses, so
// the Dig is planned on the shuffled library) and the Draw after it.
TEST_F(T8512AfterTheShufflePauseTest, ShuffleBeforeDigIsSupported)
{
    const rules::FaceSupport s =
        rules::checkSupport(rules::CardScript::parse(QString::fromLatin1(kReturnsScript)).faces[0]);
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_TRUE(s.abilities[0].supported);
}

// The pause goes on to the Dig and then the Draw: the ten exiled cards come out of the shuffled library, and each
// player answers their own draw.
TEST_F(T8512AfterTheShufflePauseTest, DigExilesFromTheShuffledLibraryThenEachPlayerDraws)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Returns", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int spellId = spell->getId();
    QSet<int> pool = idSet(players[0], ZoneNames::DECK);
    pool.unite(idSet(players[0], ZoneNames::HAND));
    pool.unite(idSet(players[0], ZoneNames::GRAVE));
    const int libraryBefore = int(ids(players[0], ZoneNames::DECK).size());
    const int handBefore = int(ids(players[0], ZoneNames::HAND).size());
    const int graveBefore = int(ids(players[0], ZoneNames::GRAVE).size());
    int libraryBeforeOpp[2] = {};
    for (int i = 1; i < 3; ++i) {
        libraryBeforeOpp[i - 1] = int(ids(players[i], ZoneNames::DECK).size());
    }
    const int chosen[3] = {2, 0, 3};
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusal(ges).toStdString();
    for (int n = 0; n < 3; ++n) {
        EXPECT_GE(answerNextDraw(players, chosen), 0) << "player " << n << " was not asked how many to draw";
    }
    EXPECT_EQ(game->getPendingResolve(), nullptr);

    QList<int> exiled = ids(players[0], ZoneNames::EXILE);
    EXPECT_EQ(exiled.size(), 10) << "the Dig exiles ten cards";
    for (int id : exiled) {
        EXPECT_TRUE(pool.contains(id)) << "an exiled card came from the shuffled pool";
    }
    for (int i = 0; i < 3; ++i) {
        EXPECT_EQ(int(ids(players[i], ZoneNames::HAND).size()), chosen[i])
            << "player " << i << " drew exactly what they answered (their hand was shuffled in first)";
    }
    EXPECT_EQ(int(ids(players[0], ZoneNames::DECK).size()), libraryBefore + handBefore + graveBefore - 10 - chosen[0]);
    for (int i = 1; i < 3; ++i) {
        EXPECT_EQ(int(ids(players[i], ZoneNames::DECK).size()), libraryBeforeOpp[i - 1] - chosen[i]);
    }
    EXPECT_FALSE(ids(players[0], ZoneNames::GRAVE).isEmpty());
    EXPECT_EQ(ids(players[0], ZoneNames::GRAVE).count(spellId), 1) << "only the resolved spell is in the graveyard";
}

// Fewer than ten cards in the shuffled library: the Dig takes what there is, and the draws ask for nothing.
TEST_F(T8512AfterTheShufflePauseTest, DigWithFewerThanTenCardsLeftExilesThemAll)
{
    startGame(10, 2, 0, 0); // seven drawn at start: three in the library, seven in hand
    Server_Card *spell = put(players[0], "Test Returns", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int libraryBefore = int(ids(players[0], ZoneNames::DECK).size());
    const int handBefore = int(ids(players[0], ZoneNames::HAND).size());
    const int graveBefore = int(ids(players[0], ZoneNames::GRAVE).size());
    ASSERT_LT(libraryBefore + handBefore + graveBefore, 10);
    const int chosen[3] = {0, 0, 0};
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusal(ges).toStdString();
    while (answerNextDraw(players, chosen) >= 0) {
    }
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(int(ids(players[0], ZoneNames::EXILE).size()), libraryBefore + handBefore + graveBefore)
        << "everything left was exiled";
    for (int i = 0; i < 3; ++i) {
        EXPECT_TRUE(ids(players[i], ZoneNames::HAND).isEmpty()) << "nobody drew";
    }
}

// The support side: a ChangeZoneAll with a RememberChanged$ selector followed by a DigUntil after the shuffle.
TEST_F(T8512AfterTheShufflePauseTest, ShuffleBeforeDigUntilIsSupported)
{
    const rules::FaceSupport s =
        rules::checkSupport(rules::CardScript::parse(QString::fromLatin1(kCollisionScript)).faces[0]);
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_TRUE(s.abilities[0].supported);
}

// RememberChanged$ Card.!token keeps only the non-token creatures: a player who shuffled only a token is not a
// RememberedOwner, so nothing is revealed for them, while each other player reveals until a creature.
TEST_F(T8512AfterTheShufflePauseTest, RememberChangedFilterSkipsATokenOnlyPlayer)
{
    server.library.addTokenScript("w_1_1_test", "Name:Test Soldier Token\nTypes:Creature Soldier\nPT:1/1\nOracle:\n");
    startGame();
    put(players[0], "Test Bear");
    put(players[0], "Test Bear");
    put(players[1], "Test Bear");
    Server_Card *maker = put(players[2], "Test Maker", ZoneNames::STACK);
    ASSERT_NE(maker, nullptr);
    GameEventStorage tokenGes;
    ASSERT_EQ(resolve(players[2], maker, tokenGes), Response::RespOk) << refusal(tokenGes).toStdString();
    ASSERT_EQ(zone(players[2], ZoneNames::TABLE)->getCards().size(), 1);
    Server_Card *spell = put(players[0], "Test Collision", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusal(ges).toStdString();
    ASSERT_TRUE(refusal(ges).isEmpty()) << refusal(ges).toStdString();
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "the dig asks nobody";
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_EQ(zone(players[2], ZoneNames::TABLE)->getCards().size(), 0)
        << "a token-only player is not remembered, so nothing is revealed for them";
}

// One undo takes back the shuffle, the Dig and the draws: the pause never splits a resolve into two units.
TEST_F(T8512AfterTheShufflePauseTest, UndoAcrossThePauseTakesBackTheWholeSpell)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Returns", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const QList<int> libraryBefore = ids(players[0], ZoneNames::DECK);
    const QList<int> handBefore = ids(players[0], ZoneNames::HAND);
    const QList<int> graveBefore = ids(players[0], ZoneNames::GRAVE);
    const int chosen[3] = {1, 1, 1};
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusal(ges).toStdString();
    for (int n = 0; n < 3; ++n) {
        ASSERT_GE(answerNextDraw(players, chosen), 0);
    }
    ASSERT_EQ(game->getPendingResolve(), nullptr);
    ASSERT_FALSE(ids(players[0], ZoneNames::EXILE).isEmpty()) << "the Dig ran after the pause";
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(ids(players[0], ZoneNames::DECK), libraryBefore) << "the shuffle, the Dig and the draws are taken back";
    EXPECT_EQ(ids(players[0], ZoneNames::HAND), handBefore);
    EXPECT_EQ(ids(players[0], ZoneNames::GRAVE), graveBefore);
    EXPECT_TRUE(ids(players[0], ZoneNames::EXILE).isEmpty());
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1) << "the spell is back on the stack";
    EXPECT_FALSE(game->hasResolveHistory()) << "both segments were one undo unit";
}

} // namespace
