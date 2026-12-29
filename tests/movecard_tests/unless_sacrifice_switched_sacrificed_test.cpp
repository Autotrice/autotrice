/** @file unless_sacrifice_switched_sacrificed_test.cpp
 *  @brief t8-935: a Draw gated on `ConditionDefined$ Sacrificed` after a switched Sac unless (Vraska, Golgari Queen
 * shape).
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_mana.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <QStringList>
#include <deque>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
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
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

class QuietRng : public RNG_Abstract
{
public:
    std::deque<int> queue; ///< the next results, front first; the low end once it runs out
    unsigned int rand(int min, int) override
    {
        if (queue.empty()) {
            return static_cast<unsigned int>(min);
        }
        const int next = queue.front();
        queue.pop_front();
        return static_cast<unsigned int>(next);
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
    {"queen", "Name:Test Queen\nManaCost:2 B G\nTypes:Legendary Planeswalker Vraska\nLoyalty:4\n"
              "A:AB$ GainLife | Cost$ AddCounter<2/LOYALTY> | Planeswalker$ True | LifeAmount$ 1 | "
              "UnlessCost$ Sac<1/Permanent.Other> | UnlessSwitched$ True | UnlessPayer$ You | SubAbility$ DBDraw\n"
              "SVar:DBDraw:DB$ Draw | ConditionDefined$ Sacrificed | ConditionPresent$ Card | ConditionCompare$ GE1\n"},
    {"selfqueen",
     "Name:Test Self Queen\nManaCost:2 B G\nTypes:Legendary Planeswalker Vraska\nLoyalty:4\n"
     "A:AB$ GainLife | Cost$ AddCounter<2/LOYALTY> | Planeswalker$ True | LifeAmount$ 1 | "
     "UnlessCost$ Sac<1/CARDNAME> | UnlessSwitched$ True | UnlessPayer$ You | SubAbility$ DBDraw\n"
     "SVar:DBDraw:DB$ Draw | ConditionDefined$ Sacrificed | ConditionPresent$ Card | ConditionCompare$ GE1\n"},
    {"miller", "Name:Test Miller\nManaCost:2\nTypes:Artifact\n"
               "A:AB$ Mill | Cost$ T | NumCards$ 2 | RememberMilled$ True | UnlessCost$ Sac<1/Permanent.Other> | "
               "UnlessSwitched$ True | UnlessPayer$ You | SubAbility$ DBGain\n"
               "SVar:DBGain:DB$ GainLife | LifeAmount$ X | SubAbility$ DBCleanup\n"
               "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\nSVar:X:Remembered$Amount\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Queen", "Test Self Queen", "Test Miller"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class UnlessSacSwitchedTest : public ::testing::Test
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
};

/// Answers the pending prompt with @p option (0 is yes / pay).
#define ANSWER(player, option)                                                                                         \
    do {                                                                                                               \
        const PendingResolve *pending = game->getPendingResolve();                                                     \
        ASSERT_NE(pending, nullptr);                                                                                   \
        Command_PromptResponse response;                                                                               \
        response.set_prompt_id(pending->promptId);                                                                     \
        if (pending->spec.kind == PromptSpec::PickCards) {                                                             \
            for (int each = 0; each < pending->spec.min; ++each) {                                                     \
                response.add_option(each);                                                                             \
            }                                                                                                          \
        } else {                                                                                                       \
            response.add_option(option);                                                                               \
        }                                                                                                              \
        GameEventStorage answerEvents;                                                                                 \
        ResponseContainer answerRc(0);                                                                                 \
        const Response::ResponseCode answerCode = (player)->cmdPromptResponse(response, answerRc, answerEvents);       \
        ASSERT_EQ(answerCode, Response::RespOk);                                                                       \
        answerEvents.sendToGame(game);                                                                                 \
    } while (false)

Response::ResponseCode activate(Server_Player *player, Server_Card *card, GameEventStorage &ges)
{
    Command_ActivateAbility cmd;
    cmd.set_card_id(card->getId());
    cmd.set_ability_index(0);
    cmd.set_pay_cost(false);
    ResponseContainer rc(0);
    return player->cmdActivateAbility(cmd, rc, ges);
}

TEST_F(UnlessSacSwitchedTest, PayingTheSacrificeGainsLifeAndDraws)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *queen = put(p, "Test Queen");
    Server_Card *bear = put(p, "Test Bear");
    ASSERT_NE(queen, nullptr);
    ASSERT_NE(bear, nullptr);
    const int hand = zone(p, ZoneNames::HAND)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(activate(p, queen, ges), Response::RespOk);
    Server_Card *token = zone(p, ZoneNames::STACK)->getCards().last();
    GameEventStorage ges2;
    ASSERT_EQ(resolve(p, token, ges2), Response::RespOk);
    ANSWER(p, 0); // pay: sacrifice another permanent
    for (int guard = 0; game->getPendingResolve() && guard < 4; ++guard) {
        ANSWER(p, 0);
    }
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(p->getLifeTotal(), 41);
    EXPECT_EQ(zone(p, ZoneNames::HAND)->getCards().size(), hand + 1);
    EXPECT_EQ(bear->getZone()->getName(), QString(ZoneNames::GRAVE));
    EXPECT_EQ(queen->getZone()->getName(), QString(ZoneNames::TABLE));
}

TEST_F(UnlessSacSwitchedTest, SacrificingItselfStillRecordsTheSacrificedCard)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *queen = put(p, "Test Self Queen");
    ASSERT_NE(queen, nullptr);
    const int hand = zone(p, ZoneNames::HAND)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(activate(p, queen, ges), Response::RespOk);
    Server_Card *token = zone(p, ZoneNames::STACK)->getCards().last();
    GameEventStorage ges2;
    ASSERT_EQ(resolve(p, token, ges2), Response::RespOk);
    ANSWER(p, 0); // pay: sacrifice itself
    for (int guard = 0; game->getPendingResolve() && guard < 4; ++guard) {
        ANSWER(p, 0);
    }
    EXPECT_EQ(p->getLifeTotal(), 41);
    EXPECT_EQ(zone(p, ZoneNames::HAND)->getCards().size(), hand + 1);
    EXPECT_EQ(queen->getZone()->getName(), QString(ZoneNames::GRAVE));
}

TEST_F(UnlessSacSwitchedTest, ASacrificedCardIsNotCountedAmongTheMilledOnes)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *miller = put(p, "Test Miller");
    Server_Card *bear = put(p, "Test Bear");
    ASSERT_NE(miller, nullptr);
    ASSERT_NE(bear, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(activate(p, miller, ges), Response::RespOk);
    Server_Card *token = zone(p, ZoneNames::STACK)->getCards().last();
    GameEventStorage ges2;
    ASSERT_EQ(resolve(p, token, ges2), Response::RespOk);
    ANSWER(p, 0);
    for (int guard = 0; game->getPendingResolve() && guard < 4; ++guard) {
        ANSWER(p, 0);
    }
    EXPECT_EQ(bear->getZone()->getName(), QString(ZoneNames::GRAVE));
    EXPECT_EQ(p->getLifeTotal(), 42) << "two milled cards; the sacrificed one is no third";
}

TEST_F(UnlessSacSwitchedTest, DecliningGainsNothingAndDrawsNothing)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *queen = put(p, "Test Queen");
    Server_Card *bear = put(p, "Test Bear");
    ASSERT_NE(queen, nullptr);
    const int hand = zone(p, ZoneNames::HAND)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(activate(p, queen, ges), Response::RespOk);
    Server_Card *token = zone(p, ZoneNames::STACK)->getCards().last();
    GameEventStorage ges2;
    ASSERT_EQ(resolve(p, token, ges2), Response::RespOk);
    ANSWER(p, 1); // decline
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(p->getLifeTotal(), 40);
    EXPECT_EQ(zone(p, ZoneNames::HAND)->getCards().size(), hand);
    EXPECT_EQ(bear->getZone()->getName(), QString(ZoneNames::TABLE));
}

TEST_F(UnlessSacSwitchedTest, OnlyThePlaneswalkerOnTheTableIsNotSacrificable)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *queen = put(p, "Test Queen");
    ASSERT_NE(queen, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(activate(p, queen, ges), Response::RespOk);
    Server_Card *token = zone(p, ZoneNames::STACK)->getCards().last();
    GameEventStorage ges2;
    ASSERT_EQ(resolve(p, token, ges2), Response::RespOk);
    // Nothing else to sacrifice: nothing can be paid, so no prompt is asked, nothing is gained, Vraska stays.
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(p->getLifeTotal(), 40);
    EXPECT_EQ(queen->getZone()->getName(), QString(ZoneNames::TABLE));
}

TEST_F(UnlessSacSwitchedTest, UndoRestoresTheSacrificedCardLifeAndDraw)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *queen = put(p, "Test Queen");
    Server_Card *bear = put(p, "Test Bear");
    ASSERT_NE(queen, nullptr);
    const int hand = zone(p, ZoneNames::HAND)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(activate(p, queen, ges), Response::RespOk);
    Server_Card *token = zone(p, ZoneNames::STACK)->getCards().last();
    GameEventStorage ges2;
    ASSERT_EQ(resolve(p, token, ges2), Response::RespOk);
    ANSWER(p, 0);
    for (int guard = 0; game->getPendingResolve() && guard < 4; ++guard) {
        ANSWER(p, 0);
    }
    ASSERT_EQ(p->getLifeTotal(), 41);
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(p, undoEvents), Response::RespOk);
    EXPECT_EQ(p->getLifeTotal(), 40);
    EXPECT_EQ(zone(p, ZoneNames::HAND)->getCards().size(), hand);
    EXPECT_EQ(bear->getZone()->getName(), QString(ZoneNames::TABLE));
}

} // namespace

TEST(UnlessSacSwitchedSupport, TheQueenShapeIsSupportedAndNothingMoreIsAccepted)
{
    const char *queen = kScripts[1][1];
    const rules::FaceSupport s = rules::checkSupport(rules::CardScript::parse(QString::fromLatin1(queen)).faces[0]);
    for (const auto &ability : s.abilities) {
        EXPECT_TRUE(ability.supported) << ability.reasons.join(',').toStdString();
    }
    // The gate reads a card only a switched Sac unless of the same payer records: a plain (unswitched) one is not.
    const QString plain =
        QStringLiteral("Name:Test Plain\nManaCost:2\nTypes:Artifact\n"
                       "A:AB$ GainLife | Cost$ T | LifeAmount$ 1 | UnlessCost$ Sac<1/Permanent.Other> | "
                       "UnlessPayer$ You | SubAbility$ DBDraw\n"
                       "SVar:DBDraw:DB$ Draw | ConditionDefined$ Sacrificed | ConditionPresent$ Card | "
                       "ConditionCompare$ GE1\n");
    const rules::FaceSupport p = rules::checkSupport(rules::CardScript::parse(plain).faces[0]);
    ASSERT_FALSE(p.abilities.isEmpty());
    EXPECT_FALSE(p.abilities[0].supported);

    // An earlier Remember producer would alias into Sacrificed: that shape stays refused.
    const QString aliased =
        QStringLiteral("Name:Test Alias\nManaCost:2\nTypes:Artifact\n"
                       "A:AB$ ChangeZone | Cost$ T | Origin$ Graveyard | Destination$ Hand | ValidTgts$ Card | "
                       "RememberChanged$ True | SubAbility$ DBGain\n"
                       "SVar:DBGain:DB$ GainLife | LifeAmount$ 1 | UnlessCost$ Sac<1/Permanent.Other> | "
                       "UnlessSwitched$ True | UnlessPayer$ You | SubAbility$ DBDraw\n"
                       "SVar:DBDraw:DB$ Draw | ConditionDefined$ Sacrificed | ConditionPresent$ Card | "
                       "ConditionCompare$ GE1\n");
    const rules::FaceSupport a = rules::checkSupport(rules::CardScript::parse(aliased).faces[0]);
    ASSERT_FALSE(a.abilities.isEmpty());
    EXPECT_FALSE(a.abilities[0].supported);
}
