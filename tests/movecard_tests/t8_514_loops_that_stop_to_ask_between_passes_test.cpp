/** @file t8_514_loops_that_stop_to_ask_between_passes_test.cpp
 *  @brief T8-514: a Repeat with RepeatOptional$ runs a pass, asks whether to run another, and plans the next pass from
 *         the answer. The pause happens between passes (nothing has run yet), so a yes re-plans the whole loop with
 *         one more pass and a no finishes it. Scripts are made-up cards in Forge syntax, shaped like Ad Nauseam,
 *         Kindle the Carnage and a MaxRepeat-capped loop.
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
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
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

// RNG_Abstract *rng is referenced by the server_remote library; a standalone test defines it itself.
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

// Every deck card costs 2, so the Ad Nauseam-shaped pass always takes a card worth exactly 2 life whatever the
// shuffle leaves on top. The loops are the real cards' shapes on made-up cards:
// - Test Nauseam: RepeatOptional + Dig 1 to hand + lose life equal to the revealed card's mana value.
// - Test Kindle: RepeatOptional + random discard + damage to each creature equal to that card's mana value.
// - Test Max Two: RepeatOptional capped by MaxRepeat.
// - Test Asked: RepeatOptionalMessage words the question.
const char *kScripts[][2] = {
    {"page", "Name:Test Page\nManaCost:2\nTypes:Sorcery\n"},
    {"bear", "Name:Test Bear\nManaCost:2 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"wall", "Name:Test Wall\nManaCost:2\nTypes:Creature Wall\nPT:0/12\n"},
    {"nauseam", "Name:Test Nauseam\nManaCost:2 B\nTypes:Sorcery\n"
                "A:SP$ Repeat | RepeatSubAbility$ DBDig | RepeatOptional$ True\n"
                "SVar:DBDig:DB$ Dig | DigNum$ 1 | Reveal$ True | ChangeNum$ All | ChangeValid$ Card | "
                "DestinationZone$ Hand | RememberChanged$ True | SubAbility$ DBLose\n"
                "SVar:DBLose:DB$ LoseLife | LifeAmount$ X | SubAbility$ DBCleanup\n"
                "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
                "SVar:X:Remembered$CardManaCost\n"},
    {"kindle", "Name:Test Kindle\nManaCost:2 R\nTypes:Sorcery\n"
               "A:SP$ Repeat | RepeatSubAbility$ DBDiscard | RepeatOptional$ True\n"
               "SVar:DBDiscard:DB$ Discard | Defined$ You | NumCards$ 1 | Mode$ Random | RememberDiscarded$ True | "
               "SubAbility$ DBDmgAll\n"
               "SVar:DBDmgAll:DB$ DamageAll | ValidCards$ Creature | NumDmg$ X | ConditionCheckSVar$ Y | "
               "ConditionCompare$ GE1 | SubAbility$ DBCleanup\n"
               "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
               "SVar:X:Remembered$CardManaCost\n"
               "SVar:Y:Remembered$Amount\n"},
    {"maxTwo", "Name:Test Max Two\nManaCost:B\nTypes:Sorcery\n"
               "A:SP$ Repeat | MaxRepeat$ 2 | RepeatOptional$ True | RepeatSubAbility$ DBLose\n"
               "SVar:DBLose:DB$ LoseLife | Defined$ Opponent | LifeAmount$ 1\n"},
    {"stopAsk", "Name:Test Stop Ask\nManaCost:B\nTypes:Sorcery\n"
                "A:SP$ Repeat | RepeatSubAbility$ DBHit | RepeatCheckSVar$ Z | RepeatSVarCompare$ GE1 | "
                "RepeatOptional$ True\n"
                "SVar:DBHit:DB$ LoseLife | Defined$ Opponent | LifeAmount$ 1\n"
                "SVar:Z:Number$1\n"},
    {"asked", "Name:Test Asked\nManaCost:B\nTypes:Sorcery\n"
              "A:SP$ Repeat | RepeatSubAbility$ DBLose | RepeatOptional$ True | "
              "RepeatOptionalMessage$ Lose 1 life again?\n"
              "SVar:DBLose:DB$ LoseLife | Defined$ Opponent | LifeAmount$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Nauseam", "Test Kindle", "Test Max Two", "Test Asked", "Test Stop Ask"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    deck.addCard("Test Bear", "main");
    deck.addCard("Test Wall", "main");
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Test Page", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8_514LoopsTest : public ::testing::Test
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
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to @p to and returns it.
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

    /// Puts @p name on top of @p player's library, so the next pass takes it.
    static void toTop(Server_Player *player, const QString &name)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            for (Server_Card *card : zone(player, from)->getCards()) {
                if (card->getName() != name) {
                    continue;
                }
                CardToMove move;
                move.set_card_id(card->getId());
                GameEventStorage ges;
                ASSERT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, ZoneNames::DECK), 0, 0),
                          Response::RespOk);
                return;
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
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

    static int handSize(Server_Player *player)
    {
        return zone(player, ZoneNames::HAND)->getCards().size();
    }

    static void moveOne(Server_Player *player, Server_Card *card, const char *from, const char *to, int x = 0)
    {
        Server_CardZone *source = zone(player, from);
        // A card in a hidden zone is named by its index there; anywhere else by its id.
        const int id = qstrcmp(from, ZoneNames::DECK) == 0 ? int(source->getCards().indexOf(card)) : card->getId();
        CardToMove move;
        move.set_card_id(id);
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, source, {&move}, zone(player, to), x, 0), Response::RespOk);
    }

    static QString scriptOf(const char *key)
    {
        for (const auto &[path, text] : kScripts) {
            if (qstrcmp(path, key) == 0) {
                return QString::fromLatin1(text);
            }
        }
        return {};
    }

    /// Answers the open between-passes question: option 0 is Yes, option 1 is No.
    void answerRepeat(Server_Player *player, bool yes)
    {
        ASSERT_NE(game->getPendingResolve(), nullptr) << "the loop should ask between passes";
        ASSERT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::Confirm);
        GameEventStorage ges;
        ASSERT_EQ(answer(player, game->getPendingResolve()->promptId, {yes ? 0u : 1u}, ges), Response::RespOk);
    }

    Response::ResponseCode cast(const QString &name)
    {
        Server_Card *spell = put(players[0], name, ZoneNames::STACK);
        GameEventStorage ges;
        return resolve(players[0], spell, ges);
    }
};

TEST_F(T8_514LoopsTest, NoAfterTheFirstPassRunsItOnce)
{
    startGame();
    toTop(players[0], "Test Page");
    const int hand = handSize(players[0]);
    const int life = players[0]->getLifeTotal();
    ASSERT_EQ(cast("Test Nauseam"), Response::RespOk);
    answerRepeat(players[0], false);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(handSize(players[0]), hand + 1) << "the first pass always runs";
    EXPECT_EQ(players[0]->getLifeTotal(), life - 2) << "the revealed card's mana value";
}

TEST_F(T8_514LoopsTest, YesThreeTimesThenNoRunsFourPasses)
{
    startGame();
    for (int i = 0; i < 4; ++i) {
        toTop(players[0], "Test Page");
    }
    const int hand = handSize(players[0]);
    const int life = players[0]->getLifeTotal();
    ASSERT_EQ(cast("Test Nauseam"), Response::RespOk);
    for (int i = 0; i < 3; ++i) {
        answerRepeat(players[0], true);
    }
    answerRepeat(players[0], false);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(handSize(players[0]), hand + 4);
    EXPECT_EQ(players[0]->getLifeTotal(), life - 8);
}

TEST_F(T8_514LoopsTest, MaxRepeatCapsTheQuestions)
{
    startGame();
    ASSERT_EQ(cast("Test Max Two"), Response::RespOk);
    answerRepeat(players[0], true);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "two passes is the MaxRepeat cap";
    EXPECT_EQ(players[1]->getLifeTotal(), 38);
}

TEST_F(T8_514LoopsTest, TheOptionalMessageIsTheQuestion)
{
    startGame();
    ASSERT_EQ(cast("Test Asked"), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->spec.text, QStringLiteral("Lose 1 life again?"));
    answerRepeat(players[0], false);
    EXPECT_EQ(players[1]->getLifeTotal(), 39);
}

TEST_F(T8_514LoopsTest, KindleRepeatsItsDiscardAndDamage)
{
    startGame();
    const rules::FaceSupport support = rules::checkSupport(rules::CardScript::parse(scriptOf("kindle")).faces[0]);
    ASSERT_FALSE(support.abilities.isEmpty());
    ASSERT_TRUE(support.abilities.first().reasons.isEmpty())
        << support.abilities.first().reasons.join(',').toStdString();
    Server_Card *wall = put(players[0], "Test Wall");
    ASSERT_NE(wall, nullptr);
    for (int i = 0; i < 2; ++i) {
        toTop(players[0], "Test Page");
    }
    for (int i = 0; i < 2; ++i) {
        // A known card in hand: every deck card costs 2, so each discard deals exactly 2.
        moveOne(players[0], zone(players[0], ZoneNames::DECK)->getCards().first(), ZoneNames::DECK, ZoneNames::HAND);
    }
    const int hand = handSize(players[0]);
    ASSERT_EQ(cast("Test Kindle"), Response::RespOk);
    answerRepeat(players[0], false);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(handSize(players[0]), hand - 1) << "one random discard";
    EXPECT_EQ(wall->getDamage(), 2) << "the discarded card's mana value";
}

TEST_F(T8_514LoopsTest, AnEmptyLibraryStillLetsThePlayerStop)
{
    // Ad Nauseam with nothing left to reveal: the pass finds no card, so it loses no life, and the question is asked
    // again. Answering no finishes cleanly instead of looping for ever.
    startGame();
    Server_CardZone *library = zone(players[0], ZoneNames::DECK);
    Server_CardZone *grave = zone(players[0], ZoneNames::GRAVE);
    Server_Card *spell = nullptr;
    for (Server_Card *card : library->getCards()) {
        if (card->getName() == "Test Nauseam") {
            spell = card;
            break;
        }
    }
    ASSERT_NE(spell, nullptr);
    moveOne(players[0], spell, ZoneNames::DECK, ZoneNames::HAND);
    while (!library->getCards().isEmpty()) {
        moveOne(players[0], library->getCards().first(), ZoneNames::DECK, ZoneNames::GRAVE);
    }
    Server_Card *page = nullptr;
    for (Server_Card *card : grave->getCards()) {
        if (card->getName() == "Test Page") {
            page = card;
            break;
        }
    }
    ASSERT_NE(page, nullptr);
    moveOne(players[0], page, ZoneNames::GRAVE, ZoneNames::DECK);
    const int hand = handSize(players[0]);
    const int life = players[0]->getLifeTotal();
    ASSERT_EQ(cast("Test Nauseam"), Response::RespOk);
    answerRepeat(players[0], true); // the empty reveal runs nothing
    answerRepeat(players[0], false);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(handSize(players[0]), hand) << "the one page drawn; the spell itself left the hand";
    EXPECT_EQ(players[0]->getLifeTotal(), life - 2);
}

TEST_F(T8_514LoopsTest, UndoTakesTheWholeLoopBack)
{
    startGame();
    for (int i = 0; i < 3; ++i) {
        toTop(players[0], "Test Page");
    }
    const int hand = handSize(players[0]);
    const int life = players[0]->getLifeTotal();
    Server_Card *spell = put(players[0], "Test Nauseam", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    answerRepeat(players[0], true);
    answerRepeat(players[0], false);
    ASSERT_EQ(handSize(players[0]), hand + 2);
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), hand);
    EXPECT_EQ(players[0]->getLifeTotal(), life);
}

TEST_F(T8_514LoopsTest, OptionalRepeatWithAStopConditionAsks)
{
    // The stop condition still allows a pass, so the caster is asked; a no ends the loop.
    startGame();
    ASSERT_EQ(cast("Test Stop Ask"), Response::RespOk);
    answerRepeat(players[0], true);
    answerRepeat(players[0], false);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(players[1]->getLifeTotal(), 38);
}

TEST_F(T8_514LoopsTest, RepeatOptionalWithoutAStopIsSupported)
{
    const QString text =
        QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ Repeat | RepeatSubAbility$ DBDig | "
                       "RepeatOptional$ True\nSVar:DBDig:DB$ Dig | DigNum$ 1 | ChangeNum$ All | "
                       "DestinationZone$ Hand\n");
    const rules::FaceSupport support = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
    ASSERT_FALSE(support.abilities.isEmpty());
    EXPECT_TRUE(support.abilities.first().reasons.isEmpty())
        << support.abilities.first().reasons.join(',').toStdString();
}

} // namespace
