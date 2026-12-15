/** @file object_memory_test.cpp
 *  @brief F3-1: memory-object-ref: F3-1: memory-object-ref
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_phasing.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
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
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/flow_spec.h>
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
    // F3-4: ability 0 remembers the card it draws, ability 1 reads it.
    {"keeper", "Name:Test Keeper\nManaCost:1\nTypes:Creature Bear\nPT:1/1\n"
               "A:AB$ Draw | Cost$ 0 | NumCards$ 1 | RememberDrawn$ True\n"
               "A:AB$ GainLife | Cost$ 0 | LifeAmount$ X\n"
               "SVar:X:Remembered$Amount\n"},
    // F3-4: remembers and clears it within one chain; a second ability reads it.
    {"sweeper", "Name:Test Sweeper\nManaCost:1\nTypes:Creature Bear\nPT:1/1\n"
                "A:AB$ Draw | Cost$ 0 | NumCards$ 1 | RememberDrawn$ True | SubAbility$ DBClean\n"
                "SVar:DBClean:DB$ Cleanup | ClearRemembered$ True\n"
                "A:AB$ Draw | Cost$ 0 | NumCards$ 1 | Defined$ Remembered\n"},
    // F3-4: ability 0 draws and remembers; ability 1 remembers too but a discard it cannot choose refuses it.
    {"refuser", "Name:Test Refuser\nManaCost:1\nTypes:Creature Bear\nPT:1/1\n"
                "A:AB$ Draw | Cost$ 0 | NumCards$ 1 | RememberDrawn$ True\n"
                "A:AB$ Draw | Cost$ 0 | NumCards$ 1 | RememberDrawn$ True | SubAbility$ DBDiscard\n"
                "SVar:DBDiscard:DB$ Discard | Defined$ You | NumCards$ 1 | Mode$ TgtChoose\n"
                "A:AB$ GainLife | Cost$ 0 | LifeAmount$ X\n"
                "SVar:X:Remembered$Amount\n"},
    // F3-4: remembers, but nothing else reads it: the permanent keeps nothing.
    {"loner", "Name:Test Loner\nManaCost:1\nTypes:Creature Bear\nPT:1/1\n"
              "A:AB$ Draw | Cost$ 0 | NumCards$ 1 | RememberDrawn$ True | SubAbility$ DBRead\n"
              "SVar:DBRead:DB$ GainLife | LifeAmount$ X\n"
              "SVar:X:Remembered$Amount\n"},
    // F3-4: ability 0 makes a token and remembers it; ability 1 reads it.
    {"tokener", "Name:Test Tokener\nManaCost:1\nTypes:Creature Bear\nPT:1/1\n"
                "A:AB$ Token | Cost$ 0 | TokenScript$ w_1_1_test | RememberTokens$ True\n"
                "A:AB$ GainLife | Cost$ 0 | LifeAmount$ X\n"
                "SVar:X:Remembered$Amount\n"},
    // F3-4: ability 0 offers a reflexive trigger whose chain remembers; ability 1 reads it.
    {"reflexer", "Name:Test Reflexer\nManaCost:1\nTypes:Creature Bear\nPT:1/1\n"
                 "A:AB$ ImmediateTrigger | Cost$ 0 | Execute$ TrigRem\n"
                 "SVar:TrigRem:DB$ Draw | NumCards$ 1 | RememberDrawn$ True\n"
                 "SVar:TrigBad:DB$ NotAnApiAtAll | RememberDrawn$ True\n"
                 "A:AB$ GainLife | Cost$ 0 | LifeAmount$ X\n"
                 "SVar:X:Remembered$Amount\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Keeper", "Test Sweeper", "Test Refuser", "Test Loner", "Test Tokener", "Test Reflexer"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 26; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ObjectMemoryTest : public ::testing::Test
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
        server.library.addTokenScript("w_1_1_test", "Name:Test Token\nManaCost:no cost\nColors:white\n"
                                                    "Types:Creature Cat\nPT:1/1\nOracle:\n");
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

    /// Activates ability @p index of @p source and resolves the token; returns the resolve's code.
    Response::ResponseCode activateAndResolve(Server_Card *source, int index, GameEventStorage &ges)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(source->getId());
        cmd.set_ability_index(index);
        ResponseContainer rc(0);
        const Response::ResponseCode activated = players[0]->cmdActivateAbility(cmd, rc, ges);
        if (activated != Response::RespOk) {
            return activated;
        }
        Server_Card *token = zone(players[0], ZoneNames::STACK)->getCards().last();
        return resolve(players[0], token, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

// Moves @p card to @p to; the card keeps its object only when it stays a plain move (not a token).
static void sendTo(Server_Player *player, Server_Card *card, const char *to)
{
    CardToMove move;
    move.set_card_id(card->getId());
    GameEventStorage ges;
    ASSERT_EQ(player->moveCard(ges, card->getZone(), {&move}, player->getZones().value(to), 0, 0), Response::RespOk);
}

TEST_F(ObjectMemoryTest, ImprintedCardThatStaysIsStillImprinted)
{
    startGame();
    Server_Card *source = put(players[0], "Test Bear");
    Server_Card *kept = put(players[0], "Test Bear", ZoneNames::EXILE);
    ASSERT_NE(kept, nullptr);
    source->setImprintedCards({kept});
    EXPECT_EQ(source->getImprintedCards(), QList<Server_Card *>({kept}));
}

TEST_F(ObjectMemoryTest, ImprintedCardThatLeavesAndReturnsIsANewObject)
{
    startGame();
    Server_Card *source = put(players[0], "Test Bear");
    Server_Card *kept = put(players[0], "Test Bear", ZoneNames::EXILE);
    ASSERT_NE(kept, nullptr);
    source->setImprintedCards({kept});
    const int id = kept->getId();
    sendTo(players[0], kept, ZoneNames::HAND);
    EXPECT_TRUE(source->getImprintedCards().isEmpty());
    Server_Card *back = zone(players[0], ZoneNames::HAND)->getCard(id);
    ASSERT_NE(back, nullptr);
    sendTo(players[0], back, ZoneNames::EXILE);
    EXPECT_TRUE(source->getImprintedCards().isEmpty());
}

TEST_F(ObjectMemoryTest, ChosenCardIsStillReadAfterItMoved)
{
    startGame();
    Server_Card *source = put(players[0], "Test Bear");
    Server_Card *chosen = put(players[0], "Test Bear");
    ASSERT_NE(chosen, nullptr);
    source->setChosenCards({chosen});
    sendTo(players[0], chosen, ZoneNames::GRAVE);
    EXPECT_EQ(source->getChosenCards().size(), 1);
}

TEST_F(ObjectMemoryTest, ImprintEffectThenResetAndImprintAgain)
{
    startGame();
    Server_Card *source = put(players[0], "Test Bear");
    Server_Card *a = put(players[0], "Test Bear", ZoneNames::EXILE);
    ASSERT_NE(a, nullptr);
    GameEventStorage ges;
    QList<ResolveUndoStep> undo;
    effecthandlers::makeImprintEffect(source, {a})->execute(ges, undo);
    EXPECT_EQ(source->getImprintedCards(), QList<Server_Card *>({a}));
    // undo puts the previous (empty) list back, then the same card is imprinted again
    source->setImprintedCards({});
    EXPECT_TRUE(source->getImprintedCards().isEmpty());
    undo.clear();
    effecthandlers::makeImprintEffect(source, {a})->execute(ges, undo);
    EXPECT_EQ(source->getImprintedCards(), QList<Server_Card *>({a}));
    // a record that undo takes of a card already put back reads back
    source->setImprintedCards(source->getImprintedCards());
    EXPECT_EQ(source->getImprintedCards(), QList<Server_Card *>({a}));
}

TEST_F(ObjectMemoryTest, LaterLinkMoveOfAnImprintedCardIsKeptAtTheEndOfTheResolve)
{
    startGame();
    Server_Card *source = put(players[0], "Test Bear");
    Server_Card *a = put(players[0], "Test Bear", ZoneNames::EXILE);
    ASSERT_NE(a, nullptr);
    GameEventStorage ges;
    QList<ResolveUndoStep> undo;
    auto imprint = effecthandlers::makeImprintEffect(source, {a});
    imprint->execute(ges, undo);
    sendTo(players[0], a, ZoneNames::HAND); // a later link of the same resolve moves it
    imprint->finish();
    EXPECT_EQ(source->getImprintedCards(), QList<Server_Card *>({a}));
    // a move in a later resolve is still a new object
    sendTo(players[0], a, ZoneNames::GRAVE);
    EXPECT_TRUE(source->getImprintedCards().isEmpty());
}

// F3-3: remembered on the permanent.
static void undoAll(Server_Game *game, QList<ResolveUndoStep> &steps)
{
    GameEventStorage ges;
    for (int i = steps.size() - 1; i >= 0; --i) {
        ASSERT_TRUE(steps[i].kind == ResolveUndoStep::Handler);
        EffectHandlerRegistry::instance().findFamily(steps[i].handler)->undo(game, steps[i], ges);
    }
    steps.clear();
}

using effecthandlers::makeRememberEffect;
using effecthandlers::RememberMode;

TEST_F(ObjectMemoryTest, FreshPermanentRemembersNothingAndIsUnknown)
{
    startGame();
    Server_Card *source = put(players[0], "Test Bear");
    EXPECT_TRUE(source->getRememberedCards().isEmpty());
    EXPECT_TRUE(source->getRememberedPlayers().isEmpty());
    EXPECT_FALSE(source->isRememberedKnown());
}

TEST_F(ObjectMemoryTest, RememberReplaceWritesCardsAndPlayersAndMakesThemKnown)
{
    startGame();
    Server_Card *source = put(players[0], "Test Bear");
    Server_Card *a = put(players[0], "Test Bear", ZoneNames::EXILE);
    Server_Card *b = put(players[1], "Test Bear", ZoneNames::GRAVE);
    ASSERT_TRUE(a && b);
    GameEventStorage ges;
    QList<ResolveUndoStep> undo;
    makeRememberEffect(source, {a}, {1}, RememberMode::Replace)->execute(ges, undo);
    EXPECT_EQ(source->getRememberedCards(), QList<Server_Card *>({a}));
    EXPECT_EQ(source->getRememberedPlayers(), QList<int>({1}));
    EXPECT_TRUE(source->isRememberedKnown());
    makeRememberEffect(source, {b}, {2}, RememberMode::Replace)->execute(ges, undo);
    EXPECT_EQ(source->getRememberedCards(), QList<Server_Card *>({b}));
    EXPECT_EQ(source->getRememberedPlayers(), QList<int>({2}));
    EXPECT_EQ(undo.size(), 2);
    undoAll(game, undo);
    EXPECT_TRUE(source->getRememberedCards().isEmpty());
    EXPECT_TRUE(source->getRememberedPlayers().isEmpty());
    EXPECT_FALSE(source->isRememberedKnown());
}

TEST_F(ObjectMemoryTest, RememberAppendAddsWithoutDuplicatesAndUndoes)
{
    startGame();
    Server_Card *source = put(players[0], "Test Bear");
    Server_Card *a = put(players[0], "Test Bear", ZoneNames::EXILE);
    Server_Card *b = put(players[0], "Test Bear", ZoneNames::GRAVE);
    ASSERT_TRUE(a && b);
    GameEventStorage ges;
    QList<ResolveUndoStep> undo;
    makeRememberEffect(source, {a}, {1}, RememberMode::Replace)->execute(ges, undo);
    makeRememberEffect(source, {a, b}, {1, 2}, RememberMode::Append)->execute(ges, undo);
    EXPECT_EQ(source->getRememberedCards(), QList<Server_Card *>({a, b}));
    EXPECT_EQ(source->getRememberedPlayers(), QList<int>({1, 2}));
    EXPECT_TRUE(source->isRememberedKnown());
    // undo only the append: the replace stays
    QList<ResolveUndoStep> last{undo.last()};
    undoAll(game, last);
    EXPECT_EQ(source->getRememberedCards(), QList<Server_Card *>({a}));
    EXPECT_EQ(source->getRememberedPlayers(), QList<int>({1}));
    EXPECT_TRUE(source->isRememberedKnown());
}

TEST_F(ObjectMemoryTest, AppendToAnUnknownMemoryStaysUnknown)
{
    startGame();
    Server_Card *source = put(players[0], "Test Bear");
    Server_Card *a = put(players[0], "Test Bear", ZoneNames::EXILE);
    ASSERT_NE(a, nullptr);
    GameEventStorage ges;
    QList<ResolveUndoStep> undo;
    makeRememberEffect(source, {a}, {}, RememberMode::Append)->execute(ges, undo);
    EXPECT_FALSE(source->isRememberedKnown());
}

TEST_F(ObjectMemoryTest, RememberClearEmptiesAndMakesTheEmptyMemoryKnown)
{
    startGame();
    Server_Card *source = put(players[0], "Test Bear");
    Server_Card *a = put(players[0], "Test Bear", ZoneNames::EXILE);
    ASSERT_NE(a, nullptr);
    GameEventStorage ges;
    QList<ResolveUndoStep> undo;
    makeRememberEffect(source, {a}, {1}, RememberMode::Replace)->execute(ges, undo);
    undo.clear();
    makeRememberEffect(source, {a}, {2}, RememberMode::Clear)->execute(ges, undo); // the arguments are ignored
    EXPECT_TRUE(source->getRememberedCards().isEmpty());
    EXPECT_TRUE(source->getRememberedPlayers().isEmpty());
    EXPECT_TRUE(source->isRememberedKnown()); // "nothing remembered" is an answer, not "unknown"
    undoAll(game, undo);
    EXPECT_EQ(source->getRememberedCards(), QList<Server_Card *>({a}));
    EXPECT_EQ(source->getRememberedPlayers(), QList<int>({1}));
}

TEST_F(ObjectMemoryTest, ClearUndoRestoresAnUnknownMemory)
{
    startGame();
    Server_Card *source = put(players[0], "Test Bear");
    GameEventStorage ges;
    QList<ResolveUndoStep> undo;
    makeRememberEffect(source, {}, {}, RememberMode::Clear)->execute(ges, undo);
    EXPECT_TRUE(source->isRememberedKnown());
    undoAll(game, undo);
    EXPECT_FALSE(source->isRememberedKnown());
}

TEST_F(ObjectMemoryTest, SourceLeavingBeforeTheStepRunsWritesNothing)
{
    startGame();
    Server_Card *source = put(players[0], "Test Bear");
    Server_Card *a = put(players[0], "Test Bear", ZoneNames::EXILE);
    ASSERT_NE(a, nullptr);
    sendTo(players[0], source, ZoneNames::GRAVE);
    GameEventStorage ges;
    QList<ResolveUndoStep> undo;
    makeRememberEffect(source, {a}, {1}, RememberMode::Replace)->execute(ges, undo);
    EXPECT_TRUE(undo.isEmpty());
    EXPECT_TRUE(source->getRememberedCards().isEmpty());
    EXPECT_FALSE(source->isRememberedKnown());
}

TEST_F(ObjectMemoryTest, LeavingAndReturningStartsEmptyAndUnknown)
{
    startGame();
    Server_Card *source = put(players[0], "Test Bear");
    Server_Card *a = put(players[0], "Test Bear", ZoneNames::EXILE);
    ASSERT_NE(a, nullptr);
    GameEventStorage ges;
    QList<ResolveUndoStep> undo;
    makeRememberEffect(source, {a}, {1}, RememberMode::Replace)->execute(ges, undo);
    const int id = source->getId();
    sendTo(players[0], source, ZoneNames::HAND);
    Server_Card *back = zone(players[0], ZoneNames::HAND)->getCard(id);
    ASSERT_NE(back, nullptr);
    sendTo(players[0], back, ZoneNames::TABLE);
    EXPECT_TRUE(back->getRememberedCards().isEmpty());
    EXPECT_TRUE(back->getRememberedPlayers().isEmpty());
    EXPECT_FALSE(back->isRememberedKnown());
}

TEST_F(ObjectMemoryTest, RememberedCardThatMovedIsANewObject)
{
    startGame();
    Server_Card *source = put(players[0], "Test Bear");
    Server_Card *a = put(players[0], "Test Bear", ZoneNames::EXILE);
    ASSERT_NE(a, nullptr);
    GameEventStorage ges;
    QList<ResolveUndoStep> undo;
    makeRememberEffect(source, {a}, {}, RememberMode::Replace)->execute(ges, undo);
    sendTo(players[0], a, ZoneNames::HAND);
    EXPECT_TRUE(source->getRememberedCards().isEmpty());
}

TEST_F(ObjectMemoryTest, PhasingOutAndInKeepsWhatIsRemembered)
{
    startGame();
    Server_Card *source = put(players[0], "Test Bear");
    Server_Card *a = put(players[0], "Test Bear", ZoneNames::EXILE);
    ASSERT_NE(a, nullptr);
    GameEventStorage ges;
    QList<ResolveUndoStep> undo;
    makeRememberEffect(source, {a}, {1}, RememberMode::Replace)->execute(ges, undo);
    phasing::phaseOut(ges, source);
    ASSERT_TRUE(source->getPhasedOut());
    EXPECT_EQ(source->getRememberedCards(), QList<Server_Card *>({a})); // CR 702.26d: not a zone change
    phasing::phaseIn(ges, source);
    EXPECT_EQ(source->getRememberedCards(), QList<Server_Card *>({a}));
    EXPECT_EQ(source->getRememberedPlayers(), QList<int>({1}));
    EXPECT_TRUE(source->isRememberedKnown());
}

TEST_F(ObjectMemoryTest, SnapshotRestoreCoversTheRememberedMemory)
{
    startGame();
    Server_Card *source = put(players[0], "Test Bear");
    Server_Card *a = put(players[0], "Test Bear", ZoneNames::EXILE);
    ASSERT_NE(a, nullptr);
    const CardRulesState snap = source->snapshotRules();
    source->setRemembered({a}, {1}, true);
    source->restoreRules(snap);
    EXPECT_TRUE(source->getRememberedCards().isEmpty());
    EXPECT_FALSE(source->isRememberedKnown());
}

TEST_F(ObjectMemoryTest, ChainThatRemembersIsWrittenOntoThePermanentThatReadsItElsewhere)
{
    startGame();
    Server_Card *source = put(players[0], "Test Keeper");
    ASSERT_NE(source, nullptr);
    EXPECT_FALSE(source->isRememberedKnown());
    GameEventStorage ges;
    const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
    ASSERT_EQ(activateAndResolve(source, 0, ges), Response::RespOk);
    ASSERT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore + 1);
    EXPECT_TRUE(source->isRememberedKnown());
    EXPECT_EQ(source->getRememberedCards().size(), 1);
    EXPECT_TRUE(zone(players[0], ZoneNames::HAND)->getCards().contains(source->getRememberedCards().first()));
    // a second run grows the set until something clears it (Forge keeps remembering)
    GameEventStorage ges2;
    ASSERT_EQ(activateAndResolve(source, 0, ges2), Response::RespOk);
    EXPECT_EQ(source->getRememberedCards().size(), 2);
}

TEST_F(ObjectMemoryTest, UndoingTheResolveForgetsWhatItWrote)
{
    startGame();
    Server_Card *source = put(players[0], "Test Keeper");
    ASSERT_NE(source, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(activateAndResolve(source, 0, ges), Response::RespOk);
    ASSERT_TRUE(source->isRememberedKnown());
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_TRUE(source->getRememberedCards().isEmpty());
    EXPECT_FALSE(source->isRememberedKnown());
}

TEST_F(ObjectMemoryTest, ClearRememberedInTheChainClearsTheStoredSetToo)
{
    startGame();
    Server_Card *source = put(players[0], "Test Sweeper");
    ASSERT_NE(source, nullptr);
    Server_Card *old = put(players[0], "Test Bear", ZoneNames::EXILE);
    ASSERT_NE(old, nullptr);
    source->setRemembered({old}, {}, true);
    GameEventStorage ges;
    ASSERT_EQ(activateAndResolve(source, 0, ges), Response::RespOk);
    EXPECT_TRUE(source->getRememberedCards().isEmpty());
    EXPECT_TRUE(source->isRememberedKnown()); // "nothing remembered" is an answer
}

TEST_F(ObjectMemoryTest, PermanentWhoseMemoryNoOtherAbilityReadsKeepsNothing)
{
    startGame();
    Server_Card *source = put(players[0], "Test Loner");
    ASSERT_NE(source, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(activateAndResolve(source, 0, ges), Response::RespOk);
    EXPECT_TRUE(source->getRememberedCards().isEmpty());
    EXPECT_FALSE(source->isRememberedKnown());
}

TEST_F(ObjectMemoryTest, FaceWithARememberingAbilityTheServerCannotRunNeverClaimsToKnow)
{
    startGame();
    Server_Card *source = put(players[0], "Test Refuser");
    ASSERT_NE(source, nullptr);
    GameEventStorage ges;
    // ability 0 itself resolves, but a sibling remembering ability is manual, so the server writes nothing
    ASSERT_EQ(activateAndResolve(source, 0, ges), Response::RespOk);
    EXPECT_FALSE(source->isRememberedKnown());
    EXPECT_TRUE(source->getRememberedCards().isEmpty());
}

TEST_F(ObjectMemoryTest, LeavingAndReturningClearsTheMissedFlag)
{
    startGame();
    Server_Card *source = put(players[0], "Test Bear");
    source->markRememberedMissed();
    ASSERT_TRUE(source->isRememberedMissed());
    const int id = source->getId();
    sendTo(players[0], source, ZoneNames::HAND);
    Server_Card *back = zone(players[0], ZoneNames::HAND)->getCard(id);
    ASSERT_NE(back, nullptr);
    sendTo(players[0], back, ZoneNames::TABLE);
    EXPECT_FALSE(back->isRememberedMissed());
}

TEST_F(ObjectMemoryTest, TokensTheChainMakesAreWrittenOnceTheyExist)
{
    startGame();
    Server_Card *source = put(players[0], "Test Tokener");
    ASSERT_NE(source, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(activateAndResolve(source, 0, ges), Response::RespOk);
    EXPECT_TRUE(source->isRememberedKnown());
    EXPECT_FALSE(source->isRememberedMissed());
    const QList<Server_Card *> kept = source->getRememberedCards();
    ASSERT_EQ(kept.size(), 1);
    EXPECT_EQ(kept[0]->getName(), QString("Test Token"));
    EXPECT_EQ(kept[0]->getZone()->getName(), QString(ZoneNames::TABLE));
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_TRUE(source->getRememberedCards().isEmpty());
    EXPECT_FALSE(source->isRememberedKnown());
}

TEST_F(ObjectMemoryTest, SecondTokenResolveAddsToTheTokensAlreadyRemembered)
{
    startGame();
    Server_Card *source = put(players[0], "Test Tokener");
    ASSERT_NE(source, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(activateAndResolve(source, 0, ges), Response::RespOk);
    ASSERT_EQ(activateAndResolve(source, 0, ges), Response::RespOk);
    EXPECT_EQ(source->getRememberedCards().size(), 2);
}

TEST_F(ObjectMemoryTest, RefusedReflexiveOfferMarksTheMemoryUnknown)
{
    startGame();
    Server_Card *source = put(players[0], "Test Reflexer");
    ASSERT_NE(source, nullptr);
    source->setRemembered({}, {}, true);
    GameEventStorage ges;
    ASSERT_EQ(activateAndResolve(source, 0, ges), Response::RespOk);
    Server_Card *offer = zone(players[0], ZoneNames::STACK)->getCards().last();
    ASSERT_TRUE(offer->isOfferedTrigger());
    ASSERT_EQ(offer->getOfferedTrigger(), rules::kImmediateTriggerOffer);
    ASSERT_EQ(offer->getOfferedTriggerSource(), source);
    offer->setOfferedTriggerSvar("TrigBad"); // a chain that remembers, the server does not run
    EXPECT_EQ(resolve(players[0], offer, ges), Response::RespContextError);
    EXPECT_TRUE(source->isRememberedMissed());
    EXPECT_FALSE(source->isRememberedKnown());
}

} // namespace
