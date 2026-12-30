/** @file t8_1037_waterbend_unless_cost_test.cpp
 *  @brief t8-1037: Waterbending Lesson, Waterbend unless-cost payer (tap artifacts and creatures to pay generic)
 *         `Waterbend<N>` as an unless cost: tap artifacts and creatures, each paying {1}, and/or pay mana.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_mana.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// `RNG_Abstract *rng` is defined once for the grouped movecard suite by movecard_rng.cpp.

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
    {"artifact", "Name:Test Gadget\nManaCost:1\nTypes:Artifact\n"},
    {"land", "Name:Test Land\nTypes:Basic Land Forest\n"},
    {"lesson", "Name:Test Lesson\nManaCost:3 U\nTypes:Sorcery Lesson\n"
               "A:SP$ Draw | NumCards$ 3 | SubAbility$ DBDiscard\n"
               "SVar:DBDiscard:DB$ Discard | Defined$ You | NumCards$ 1 | Mode$ TgtChoose | UnlessCost$ Waterbend<2> | "
               "UnlessPayer$ You\n"},
};

QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

QStringList reasonsOf(const QString &text)
{
    const rules::CardScript script = rules::CardScript::parse(text);
    QStringList all;
    for (const rules::CardFace &face : script.faces) {
        const rules::FaceSupport support = rules::checkSupport(face);
        all += support.vetoReasons;
        for (const rules::AbilitySupport &ability : support.abilities) {
            all += ability.reasons;
        }
    }
    return all;
}

QString lessonWith(const QString &cost)
{
    return QStringLiteral(
               "Name:Test Lesson\nManaCost:3 U\nTypes:Sorcery Lesson\n"
               "A:SP$ Draw | NumCards$ 3 | SubAbility$ DBDiscard\n"
               "SVar:DBDiscard:DB$ Discard | Defined$ You | NumCards$ 1 | Mode$ TgtChoose | UnlessCost$ %1 | "
               "UnlessPayer$ You\n")
        .arg(cost);
}

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Gadget", "main");
    }
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Land", "main");
    }
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Lesson", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T81037WaterbendUnlessCostTest : public ::testing::Test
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
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    unsigned pendingId() const
    {
        return game->getPendingResolve() ? game->getPendingResolve()->promptId : 0;
    }

    Response::ResponseCode answer(const QList<unsigned> &options, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(pendingId());
        for (unsigned option : options) {
            cmd.add_option(option);
        }
        ResponseContainer rc(0);
        return players[0]->cmdPromptResponse(cmd, rc, ges);
    }

    Response::ResponseCode answerAmount(int amount, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(pendingId());
        cmd.add_amount(amount);
        ResponseContainer rc(0);
        return players[0]->cmdPromptResponse(cmd, rc, ges);
    }

    void setColorless(int count)
    {
        const int colorless = ManaTapper::counterIdFor(players[0], QLatin1Char('C'));
        ASSERT_GE(colorless, 0);
        ASSERT_TRUE(players[0]->getCounters().value(colorless)->setCount(count));
    }

    int colorless() const
    {
        return players[0]->getCounters().value(ManaTapper::counterIdFor(players[0], QLatin1Char('C')))->getCount();
    }

    int handSize() const
    {
        return zone(players[0], ZoneNames::HAND)->getCards().size();
    }

    /// Casts (puts on the stack and resolves) the lesson; the first prompt, if any, is pending afterwards.
    Server_Card *startLesson(GameEventStorage &ges)
    {
        Server_Card *spell = put(players[0], "Test Lesson", ZoneNames::STACK);
        EXPECT_NE(spell, nullptr);
        EXPECT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeText(ges).toStdString();
        return spell;
    }

    static QString noticeText(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }
};

TEST(T81037WaterbendSupport, TheRealScriptIsSupported)
{
    const QString script = realScript("w/waterbending_lesson.txt");
    if (script.isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    EXPECT_TRUE(reasonsOf(script).isEmpty()) << reasonsOf(script).join(",").toStdString();
}

TEST(T81037WaterbendSupport, ANonLiteralOrNonGenericWaterbendStaysRefused)
{
    for (const char *cost : {"Waterbend<X>", "Waterbend<2> R", "Waterbend<2> PayLife<1>", "Waterbend<0>"}) {
        const QStringList reasons = reasonsOf(lessonWith(QString::fromLatin1(cost)));
        EXPECT_TRUE(reasons.contains(QStringLiteral("unless:cost:") + QString::fromLatin1(cost)))
            << cost << " -> " << reasons.join(",").toStdString();
    }
}

TEST_F(T81037WaterbendUnlessCostTest, TappingTwoCreaturesIncludingASummoningSickOnePaysAndUndoUntaps)
{
    startGame();
    Server_Card *sick = put(players[0], "Test Bear");
    Server_Card *ready = put(players[0], "Test Bear");
    ASSERT_TRUE(sick && ready);
    sick->setSummoningSick(true);
    ready->setSummoningSick(false);
    const int hand = handSize();
    GameEventStorage ges;
    startLesson(ges);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::UnlessPay);
    GameEventStorage pay;
    ASSERT_EQ(answer({0}, pay), Response::RespOk) << noticeText(pay).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the two permanents to tap are picked";
    ASSERT_EQ(game->getPendingResolve()->spec.options.size(), 2);
    GameEventStorage tap;
    ASSERT_EQ(answer({0, 1}, tap), Response::RespOk) << noticeText(tap).toStdString();
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "paid: no discard";
    EXPECT_TRUE(sick->getTapped());
    EXPECT_TRUE(ready->getTapped());
    EXPECT_EQ(handSize(), hand + 3);
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_FALSE(sick->getTapped());
    EXPECT_FALSE(ready->getTapped());
    EXPECT_EQ(handSize(), hand);
}

TEST_F(T81037WaterbendUnlessCostTest, OneArtifactPlusOneManaPays)
{
    startGame();
    Server_Card *gadget = put(players[0], "Test Gadget");
    ASSERT_NE(gadget, nullptr);
    setColorless(1);
    const int hand = handSize();
    GameEventStorage ges;
    startLesson(ges);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::UnlessPay);
    GameEventStorage pay;
    ASSERT_EQ(answer({0}, pay), Response::RespOk) << noticeText(pay).toStdString();
    if (game->getPendingResolve()) {
        GameEventStorage tap;
        ASSERT_EQ(answer({0}, tap), Response::RespOk) << noticeText(tap).toStdString();
    }
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(gadget->getTapped());
    EXPECT_EQ(colorless(), 0);
    EXPECT_EQ(handSize(), hand + 3);
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_FALSE(gadget->getTapped());
    EXPECT_EQ(colorless(), 1);
    EXPECT_EQ(handSize(), hand);
}

TEST_F(T81037WaterbendUnlessCostTest, DecliningDiscardsOneCardAndTapsNothing)
{
    startGame();
    Server_Card *a = put(players[0], "Test Bear");
    Server_Card *b = put(players[0], "Test Bear");
    ASSERT_TRUE(a && b);
    const int hand = handSize();
    const int grave = zone(players[0], ZoneNames::GRAVE)->getCards().size();
    GameEventStorage ges;
    startLesson(ges);
    ASSERT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::UnlessPay);
    GameEventStorage no;
    ASSERT_EQ(answer({1}, no), Response::RespOk) << noticeText(no).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the discard is picked";
    GameEventStorage pick;
    ASSERT_EQ(answer({0}, pick), Response::RespOk) << noticeText(pick).toStdString();
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_FALSE(a->getTapped());
    EXPECT_FALSE(b->getTapped());
    EXPECT_EQ(handSize(), hand + 2);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), grave + 2) << "the spell and the discard";
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(handSize(), hand);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), grave);
}

TEST_F(T81037WaterbendUnlessCostTest, FewerThanTwoPayersOffersOnlyTheDiscard)
{
    startGame();
    Server_Card *lone = put(players[0], "Test Bear");
    ASSERT_NE(lone, nullptr);
    const int hand = handSize();
    GameEventStorage ges;
    startLesson(ges);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_NE(game->getPendingResolve()->spec.kind, PromptSpec::UnlessPay) << "nothing payable: not asked";
    GameEventStorage pick;
    ASSERT_EQ(answer({0}, pick), Response::RespOk) << noticeText(pick).toStdString();
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_FALSE(lone->getTapped());
    EXPECT_EQ(handSize(), hand + 2);
}

TEST_F(T81037WaterbendUnlessCostTest, UntappedLandCanStillPayWithAnEmptyPool)
{
    startGame();
    Server_Card *lone = put(players[0], "Test Bear");
    Server_Card *land = put(players[0], "Test Land");
    ASSERT_TRUE(lone && land);
    GameEventStorage ges;
    startLesson(ges);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::UnlessPay) << "payer is asked";
    // Pay with the land still untapped: not a silent decline (no discard), the payer is told to tap mana first.
    const int hand = handSize();
    GameEventStorage pay;
    ASSERT_EQ(answer({0}, pay), Response::RespOk) << noticeText(pay).toStdString();
    EXPECT_EQ(handSize(), hand) << "no card discarded";

    // When the pool is still empty and the land is untapped, takeUnlessMana asks again with a notice.
    ASSERT_NE(game->getPendingResolve(), nullptr) << "server re-asks for payment when pool is short";
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::UnlessPay);

    // Hand size remains unchanged after the re-ask (no card discarded yet).
    EXPECT_EQ(handSize(), hand) << "still no discard after re-ask";
}

TEST_F(T81037WaterbendUnlessCostTest, DecliningWithAShortPoolIsFinalAndAsksOnlyOnce)
{
    startGame();
    Server_Card *lone = put(players[0], "Test Bear");
    Server_Card *land = put(players[0], "Test Land");
    ASSERT_TRUE(lone && land);
    const int hand = handSize();
    GameEventStorage ges;
    startLesson(ges);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::UnlessPay);
    GameEventStorage no;
    ASSERT_EQ(answer({1}, no), Response::RespOk) << noticeText(no).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the discard is picked";
    EXPECT_NE(game->getPendingResolve()->spec.kind, PromptSpec::UnlessPay) << "the decline is not asked a second time";
    GameEventStorage pick;
    ASSERT_EQ(answer({0}, pick), Response::RespOk) << noticeText(pick).toStdString();
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_FALSE(land->getTapped());
    EXPECT_EQ(handSize(), hand + 2);
}

TEST_F(T81037WaterbendUnlessCostTest, PayTapTheLandThenPayAgainWithACreatureHelpingDoesNotStopTheResolve)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *land = put(players[0], "Test Land");
    ASSERT_TRUE(bear && land);
    bear->setSummoningSick(false);
    const int hand = handSize();
    GameEventStorage ges;
    startLesson(ges);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::UnlessPay);
    GameEventStorage pay;
    ASSERT_EQ(answer({0}, pay), Response::RespOk) << noticeText(pay).toStdString(); // Pay, pool still short
    ASSERT_NE(game->getPendingResolve(), nullptr) << "asked to tap mana first";
    setColorless(1); // the land is tapped for its mana
    GameEventStorage again;
    ASSERT_EQ(answer({0}, again), Response::RespOk) << noticeText(again).toStdString(); // Pay again
    int guard = 0;
    while (game->getPendingResolve() && guard++ < 5) {
        GameEventStorage next;
        ASSERT_EQ(answer({0}, next), Response::RespOk) << noticeText(next).toStdString();
    }
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(bear->getTapped()) << "the creature helped to pay";
    EXPECT_EQ(handSize(), hand + 3) << "paid: no discard";
}

TEST_F(T81037WaterbendUnlessCostTest, TappingOneCreatureAndPayingOneManaWhenBothAreAvailable)
{
    startGame();
    Server_Card *a = put(players[0], "Test Bear");
    Server_Card *b = put(players[0], "Test Bear");
    ASSERT_TRUE(a && b);
    a->setSummoningSick(false);
    b->setSummoningSick(false);
    setColorless(2);
    const int hand = handSize();
    GameEventStorage ges;
    startLesson(ges);
    ASSERT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::UnlessPay);
    GameEventStorage pay;
    ASSERT_EQ(answer({0}, pay), Response::RespOk) << noticeText(pay).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr) << "how many permanents to tap is chosen";
    GameEventStorage many;
    ASSERT_EQ(answerAmount(1, many), Response::RespOk) << noticeText(many).toStdString();
    while (game->getPendingResolve()) {
        GameEventStorage tap;
        ASSERT_EQ(answer({0}, tap), Response::RespOk) << noticeText(tap).toStdString();
    }
    EXPECT_EQ((a->getTapped() ? 1 : 0) + (b->getTapped() ? 1 : 0), 1);
    EXPECT_EQ(colorless(), 1);
    EXPECT_EQ(handSize(), hand + 3);
}

} // namespace
