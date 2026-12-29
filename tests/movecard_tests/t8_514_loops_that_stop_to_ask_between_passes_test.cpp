/** @file t8_514_loops_that_stop_to_ask_between_passes_test.cpp
 *  @brief T8-514, #2900: a Repeat with RepeatOptional$ runs a pass, shows what it did, then asks whether to run
 *         another ("you may repeat this process"). Everything stays one undo unit. Scripts are made-up cards in Forge
 *         syntax, shaped like Ad Nauseam, Kindle the Carnage and a MaxRepeat-capped loop.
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
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_closed.pb.h>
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

// The library cards have different mana values, so a pass's cost is only known once its card has been seen.
// - Test Nauseam: RepeatOptional + Dig 1 to hand + lose life equal to the revealed card's mana value.
// - Test Kindle: RepeatOptional + random discard + damage to each creature equal to that card's mana value.
// - Test Max Two: RepeatOptional capped by MaxRepeat.
// - Test Gain: an uncapped loop that never runs out, with a tail that runs once.
// - Test Asked: RepeatOptionalMessage words the question.
const char *kScripts[][2] = {
    {"page", "Name:Test Page\nManaCost:2\nTypes:Sorcery\n"},
    {"giant", "Name:Test Giant\nManaCost:5\nTypes:Sorcery\n"},
    {"trinket", "Name:Test Trinket\nManaCost:3\nTypes:Sorcery\n"},
    {"gain", "Name:Test Gain\nManaCost:B\nTypes:Sorcery\n"
             "A:SP$ Repeat | RepeatSubAbility$ DBGain | RepeatOptional$ True | SubAbility$ DBTail\n"
             "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"
             "SVar:DBTail:DB$ LoseLife | Defined$ Opponent | LifeAmount$ 7\n"},
    {"madman", "Name:Test Madman\nManaCost:3 B\nTypes:Creature Imp\nPT:2/2\nK:Madness:B\n"},
    {"rest", "Name:Test Rest\nManaCost:2\nTypes:Enchantment\n"
             "R:Event$ Moved | ActiveZones$ Battlefield | ValidCard$ Card | Destination$ Graveyard | "
             "ReplaceWith$ Exiled\n"
             "SVar:Exiled:DB$ ChangeZone | Origin$ All | Destination$ Exile | Defined$ ReplacedCard\n"},
    {"aimed", "Name:Test Aimed\nManaCost:B\nTypes:Sorcery\n"
              "A:SP$ Repeat | ValidTgts$ Creature | RepeatSubAbility$ DBGrow | RepeatOptional$ True\n"
              "SVar:DBGrow:DB$ PutCounter | Defined$ Targeted | CounterType$ P1P1 | CounterNum$ 1\n"},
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
    for (const char *name :
         {"Test Nauseam", "Test Kindle", "Test Max Two", "Test Asked", "Test Stop Ask", "Test Gain", "Test Aimed"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    deck.addCard("Test Giant", "main");
    deck.addCard("Test Madman", "main");
    deck.addCard("Test Rest", "main");
    deck.addCard("Test Trinket", "main");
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

    void startGame()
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
                          .automateCardEffects = true};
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

    /// Puts @p names on top of @p player's library, the first one topmost.
    static void stackTop(Server_Player *player, QStringList names)
    {
        while (!names.isEmpty()) {
            Server_Card *card = put(player, names.takeLast(), ZoneNames::EXILE);
            ASSERT_NE(card, nullptr);
            moveOne(player, card, ZoneNames::EXILE, ZoneNames::DECK);
        }
    }

    /// Makes @p names the whole hand of @p player.
    static void setHand(Server_Player *player, const QStringList &names)
    {
        Server_CardZone *hand = zone(player, ZoneNames::HAND);
        while (!hand->getCards().isEmpty()) {
            moveOne(player, hand->getCards().first(), ZoneNames::HAND, ZoneNames::DECK);
        }
        for (const QString &name : names) {
            ASSERT_NE(put(player, name, ZoneNames::HAND), nullptr);
        }
    }

    static int count(Server_Player *player, const char *in, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : zone(player, in)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
    }

    static QStringList topOf(Server_Player *player, int n)
    {
        QStringList names;
        for (const Server_Card *card : zone(player, ZoneNames::DECK)->getCards().mid(0, n)) {
            names.append(card->getName());
        }
        return names;
    }

    /// The reasons of the CARD_PARTIALLY_RESOLVED notices in @p ges.
    static QStringList partialReasons(const GameEventStorage &ges)
    {
        QStringList reasons;
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() ==
                    Event_GameLogNotice::CARD_PARTIALLY_RESOLVED) {
                reasons.append(QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason()));
            }
        }
        return reasons;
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

TEST_F(T8_514LoopsTest, TheFirstPassHasRunWhenTheQuestionComes)
{
    startGame();
    stackTop(players[0], {"Test Giant", "Test Trinket", "Test Page"});
    ASSERT_EQ(cast("Test Nauseam"), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(count(players[0], ZoneNames::HAND, "Test Giant"), 1) << "the card is in hand before the answer";
    EXPECT_EQ(count(players[0], ZoneNames::HAND, "Test Trinket"), 0);
    EXPECT_EQ(players[0]->getLifeTotal(), 35) << "its life is paid before the answer";
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Nauseam"), 1) << "still resolving";
    answerRepeat(players[0], false);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(players[0]->getLifeTotal(), 35);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Nauseam"), 0);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Nauseam"), 1);
}

TEST_F(T8_514LoopsTest, StoppingAfterThreePassesPaysForExactlyThoseCards)
{
    startGame();
    stackTop(players[0], {"Test Giant", "Test Trinket", "Test Page", "Test Bear"});
    ASSERT_EQ(cast("Test Nauseam"), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 35);
    answerRepeat(players[0], true);
    EXPECT_EQ(players[0]->getLifeTotal(), 32);
    EXPECT_EQ(count(players[0], ZoneNames::HAND, "Test Trinket"), 1);
    answerRepeat(players[0], true);
    EXPECT_EQ(players[0]->getLifeTotal(), 30);
    answerRepeat(players[0], false);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(players[0]->getLifeTotal(), 30);
    EXPECT_EQ(topOf(players[0], 1), QStringList{"Test Bear"}) << "the fourth card was never touched";
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Nauseam"), 1);
}

TEST_F(T8_514LoopsTest, ThePassLimitKeepsEveryPassAndSaysSo)
{
    startGame();
    ASSERT_EQ(cast("Test Gain"), Response::RespOk);
    int answers = 0;
    QStringList told;
    while (game->getPendingResolve() && answers < 200) {
        EXPECT_EQ(players[0]->getLifeTotal(), 41 + answers);
        GameEventStorage ges;
        ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {0u}, ges), Response::RespOk);
        ++answers;
        told += partialReasons(ges);
    }
    EXPECT_EQ(answers, 99) << "a hundred passes, a question between each two";
    EXPECT_EQ(players[0]->getLifeTotal(), 140) << "no pass is lost at the limit";
    EXPECT_EQ(players[1]->getLifeTotal(), 33) << "the rest of the spell still runs, once";
    ASSERT_EQ(told.size(), 1);
    EXPECT_TRUE(told.first().contains("100")) << told.first().toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Gain"), 1);
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
}

TEST_F(T8_514LoopsTest, MaxRepeatCapsTheQuestions)
{
    startGame();
    ASSERT_EQ(cast("Test Max Two"), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 39);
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

TEST_F(T8_514LoopsTest, KindleShowsTheDiscardAndDamageBeforeAsking)
{
    startGame();
    const rules::FaceSupport support = rules::checkSupport(rules::CardScript::parse(scriptOf("kindle")).faces[0]);
    ASSERT_FALSE(support.abilities.isEmpty());
    ASSERT_TRUE(support.abilities.first().reasons.isEmpty())
        << support.abilities.first().reasons.join(',').toStdString();
    Server_Card *wall = put(players[0], "Test Wall");
    ASSERT_NE(wall, nullptr);
    ASSERT_NE(put(players[1], "Test Bear"), nullptr);
    Server_Card *spell = put(players[0], "Test Kindle", ZoneNames::STACK);
    setHand(players[0], {"Test Giant", "Test Trinket"});
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(handSize(players[0]), 1);
    const int first = count(players[0], ZoneNames::GRAVE, "Test Giant") == 1 ? 5 : 3;
    EXPECT_EQ(wall->getDamage(), first) << "the discarded card's mana value, marked before the answer";
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1) << "nothing dies in the middle of a resolve";
    answerRepeat(players[0], true);
    EXPECT_EQ(handSize(players[0]), 0);
    EXPECT_EQ(wall->getDamage(), 8);
    answerRepeat(players[0], true); // nothing left to discard: no damage
    EXPECT_EQ(wall->getDamage(), 8);
    answerRepeat(players[0], false);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(wall->getDamage(), 8);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 1) << "lethal damage from an earlier pass";
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), 2);
    EXPECT_EQ(wall->getDamage(), 0);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
}

TEST_F(T8_514LoopsTest, AMadnessCardIsAskedAboutAfterTheLoop)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Kindle", ZoneNames::STACK);
    setHand(players[0], {"Test Madman"});
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_FALSE(game->getPendingResolve()->madness) << "the resolve isn't over yet";
    EXPECT_EQ(count(players[0], ZoneNames::EXILE, "Test Madman"), 1);
    answerRepeat(players[0], false);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Kindle"), 1);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(game->getPendingResolve()->madness);
}

TEST_F(T8_514LoopsTest, UndoWhileAskedReturnsAMadnessCard)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Kindle", ZoneNames::STACK);
    setHand(players[0], {"Test Madman"});
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(count(players[0], ZoneNames::HAND, "Test Madman"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Kindle"), 1);
}

TEST_F(T8_514LoopsTest, EveryPassFollowsAGraveyardReplacement)
{
    startGame();
    Server_Card *wall = put(players[0], "Test Wall");
    put(players[1], "Test Rest");
    Server_Card *spell = put(players[0], "Test Kindle", ZoneNames::STACK);
    setHand(players[0], {"Test Giant", "Test Trinket"});
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    answerRepeat(players[0], true);
    answerRepeat(players[0], false);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(count(players[0], ZoneNames::EXILE, "Test Giant"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::EXILE, "Test Trinket"), 1);
    EXPECT_EQ(wall->getDamage(), 8);
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), 2);
    EXPECT_EQ(wall->getDamage(), 0);
}

TEST_F(T8_514LoopsTest, TheLoopsOwnTargetHoldsForEveryPass)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *spell = put(players[0], "Test Aimed", ZoneNames::STACK);
    Command_CreateArrow arrow;
    arrow.set_start_player_id(players[0]->getPlayerId());
    arrow.set_start_zone(ZoneNames::STACK);
    arrow.set_start_card_id(spell->getId());
    arrow.set_target_player_id(players[0]->getPlayerId());
    arrow.set_target_zone(ZoneNames::TABLE);
    arrow.set_target_card_id(bear->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdCreateArrow(arrow, rc, ges), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_TRUE(partialReasons(ges).isEmpty()) << partialReasons(ges).join('|').toStdString();
    const auto counters = [&] { return bear->getCounter(bear->counterIdForType(QStringLiteral("P1P1"))); };
    EXPECT_EQ(counters(), 1);
    answerRepeat(players[0], true);
    EXPECT_EQ(counters(), 2);
    answerRepeat(players[0], false);
    EXPECT_EQ(counters(), 2);
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(counters(), 0);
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
    EXPECT_EQ(players[0]->getLifeTotal(), life - 2) << "the last card's cost, before the first question";
    answerRepeat(players[0], true); // the empty reveal runs nothing
    answerRepeat(players[0], false);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(handSize(players[0]), hand) << "the one page drawn; the spell itself left the hand";
    EXPECT_EQ(players[0]->getLifeTotal(), life - 2);
}

TEST_F(T8_514LoopsTest, UndoTakesTheWholeLoopBack)
{
    startGame();
    const QStringList top{"Test Giant", "Test Trinket", "Test Page"};
    Server_Card *spell = put(players[0], "Test Nauseam", ZoneNames::STACK);
    stackTop(players[0], top);
    const int hand = handSize(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    answerRepeat(players[0], true);
    answerRepeat(players[0], true);
    answerRepeat(players[0], false);
    ASSERT_EQ(handSize(players[0]), hand + 3);
    ASSERT_EQ(players[0]->getLifeTotal(), 30);
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), hand);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(topOf(players[0], 3), top) << "the library is back in order";
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Nauseam"), 1);
}

TEST_F(T8_514LoopsTest, UndoWhileAskedTakesEveryPassBack)
{
    startGame();
    const QStringList top{"Test Giant", "Test Trinket", "Test Page"};
    Server_Card *spell = put(players[0], "Test Nauseam", ZoneNames::STACK);
    stackTop(players[0], top);
    const int hand = handSize(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    answerRepeat(players[0], true);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(players[0]->getLifeTotal(), 32);
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(handSize(players[0]), hand);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(topOf(players[0], 3), top);
    ASSERT_EQ(count(players[0], ZoneNames::STACK, "Test Nauseam"), 1);
    GameEventStorage again;
    ASSERT_EQ(resolve(players[0], zone(players[0], ZoneNames::STACK)->getCards().first(), again), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 35) << "it can be resolved afresh";
}

TEST_F(T8_514LoopsTest, NoAnswerInTimeKeepsThePassesAndFreesTheGame)
{
    startGame();
    stackTop(players[0], {"Test Giant", "Test Trinket"});
    ASSERT_EQ(cast("Test Nauseam"), Response::RespOk);
    answerRepeat(players[0], true);
    GameEventStorage closed;
    game->closePrompt(Event_PromptClosed::TIMEOUT, QStringLiteral("nobody answered in time"), closed);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(players[0]->getLifeTotal(), 32);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Nauseam"), 1) << "left to finish by hand";
    EXPECT_EQ(partialReasons(closed).size(), 1);
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
}

TEST_F(T8_514LoopsTest, TheCasterConcedingWhileAskedFreesTheGame)
{
    startGame();
    ASSERT_EQ(cast("Test Asked"), Response::RespOk);
    answerRepeat(players[0], true);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    Command_Concede cmd;
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdConcede(cmd, rc, ges), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(game->getGameStarted());
    EXPECT_EQ(players[1]->getLifeTotal(), 38) << "what ran stays";
}

TEST_F(T8_514LoopsTest, OptionalRepeatWithAStopConditionAsks)
{
    // The stop condition still allows a pass, so the caster is asked; a no ends the loop.
    startGame();
    ASSERT_EQ(cast("Test Stop Ask"), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 39) << "the first pass comes before the question";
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
