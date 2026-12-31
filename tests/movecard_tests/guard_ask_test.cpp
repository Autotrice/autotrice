#include "game/effect_handler.h"
#include "game/effect_support_utils.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_gap_recorder.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).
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

const char *const kDraw = "Draw | NumCards$ 1";
// The top card of the library goes to the hand, which planning doesn't count.
const char *const kDig = "Dig | DigNum$ 1 | ChangeNum$ All | DestinationZone$ Hand";

// A draw (or @p first), then an optional cast of a card from hand behind a condition on the hand size.
std::string spell(const char *name, const char *compare, const char *first = kDraw)
{
    return std::string("Name:") + name +
           "\nManaCost:no cost\nTypes:Sorcery\n"
           "A:SP$ " +
           first +
           " | SubAbility$ DBCast | SpellDescription$ Draw, then maybe cast.\n"
           "SVar:DBCast:DB$ Play | Valid$ Card.YouOwn | ValidZone$ Hand | ValidSA$ Spell | WithoutManaCost$ True | "
           "Optional$ True | ConditionCheckSVar$ X | ConditionSVarCompare$ " +
           compare +
           "\n"
           "SVar:X:Count$ValidHand Card.YouOwn\n";
}

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Never", "Test Always", "Test Sooner", "Test Later"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

int partialNotices(const GameEventStorage &ges)
{
    int n = 0;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext) &&
            event.GetExtension(Event_GameLogNotice::ext).notice_type() ==
                Event_GameLogNotice::CARD_PARTIALLY_RESOLVED) {
            ++n;
        }
    }
    return n;
}

class GuardAskTest : public ::testing::Test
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
        server.library.addScript("never", QString::fromStdString(spell("Test Never", "LE0")));
        server.library.addScript("always", QString::fromStdString(spell("Test Always", "GE1")));
        server.library.addScript("later", QString::fromStdString(spell("Test Later", "GE2", kDig)));
        server.library.addScript("sooner", QString::fromStdString(spell("Test Sooner", "GE2")));
        server.library.addScript("bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n");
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
        keepAllOpeningHands(game);
    }

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    int handSize() const
    {
        return int(players[0]->getZones().value(ZoneNames::HAND)->getCards().size());
    }

    static int count(Server_Player *player, const char *zone, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : player->getZones().value(zone)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
    }

    Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    void answer(Server_Player *player, int option)
    {
        const PendingResolve *pending = game->getPendingResolve();
        ASSERT_NE(pending, nullptr);
        ASSERT_EQ(pending->spec.kind, PromptSpec::Confirm);
        Command_PromptResponse response;
        response.set_prompt_id(pending->promptId);
        response.add_option(option);
        GameEventStorage ges;
        ResponseContainer rc(0);
        ASSERT_EQ(player->cmdPromptResponse(response, rc, ges), Response::RespOk);
        ges.sendToGame(game);
    }

    /// Puts a bear in hand (so the cast has a candidate), then the spell on the stack, and resolves it.
    Server_Card *cast(const QString &name, GameEventStorage &ges, bool bearInHand = true)
    {
        if (bearInHand) {
            put(players[0], "Test Bear", ZoneNames::HAND);
        }
        Server_Card *onStack = put(players[0], name, ZoneNames::STACK);
        EXPECT_EQ(resolve(players[0], onStack, ges), Response::RespOk);
        return onStack;
    }
};

TEST_F(GuardAskTest, FailingConditionAsksNothing)
{
    startGame();
    GameEventStorage ges;
    cast("Test Never", ges);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "no question for a step that is expected to be skipped";
    EXPECT_EQ(partialNotices(ges), 0);
    EXPECT_EQ(handSize(), 2); // the bear and the drawn card; nothing cast
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Bear"), 0);
}

TEST_F(GuardAskTest, HoldingConditionStillAsks)
{
    startGame();
    GameEventStorage ges;
    cast("Test Always", ges);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answer(players[0], 0);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Bear"), 1);
}

TEST_F(GuardAskTest, DecliningLeavesTheRest)
{
    startGame();
    GameEventStorage ges;
    cast("Test Always", ges);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answer(players[0], 1);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Bear"), 0);
    EXPECT_EQ(handSize(), 2) << "the earlier draw still happened";
}

TEST_F(GuardAskTest, UndoRestoresAsOneUnit)
{
    startGame();
    const int handBefore = int(players[0]->getZones().value(ZoneNames::HAND)->getCards().size());
    GameEventStorage ges;
    cast("Test Never", ges);
    ASSERT_EQ(game->getPendingResolve(), nullptr);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(int(players[0]->getZones().value(ZoneNames::HAND)->getCards().size()), handBefore + 1)
        << "only the bear placed by the test: the draw is undone";
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Never"), 1);
}

/// #3109: the draw before it makes the condition true, and planning counts the drawn card, so the question is asked.
TEST_F(GuardAskTest, ConditionTheDrawMakesTrueStillAsks)
{
    startGame();
    GameEventStorage ges;
    cast("Test Sooner", ges);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answer(players[0], 0);
    EXPECT_EQ(partialNotices(ges), 0);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Bear"), 1);
}

/// A bear in hand is the one candidate. Planning reads one card in hand (it does not count what a Dig puts there), so
/// the step is expected to be skipped; the Dig makes it two when the step runs. The step is reported as "do it by
/// hand", never silently skipped, asks nothing, and the Dig is undone with the rest.
TEST_F(GuardAskTest, ConditionThatUnexpectedlyHoldsIsReportedNotSkipped)
{
    startGame();
    ASSERT_EQ(handSize(), 0) << "the script's threshold assumes an empty hand";
    GameEventStorage ges;
    cast("Test Later", ges);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(partialNotices(ges), 1);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Bear"), 0);
    EXPECT_EQ(handSize(), 2);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(handSize(), 1) << "only the bear the test placed";
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Later"), 1);
}

TEST(GuardAskHelpers, ConfirmPromptIsAYesNoConfirm)
{
    const PromptSpec spec = confirmPrompt(3, QStringLiteral("Draw?"));
    EXPECT_EQ(spec.kind, PromptSpec::Confirm);
    EXPECT_EQ(spec.responderId, 3);
    EXPECT_EQ(spec.text, QStringLiteral("Draw?"));
    ASSERT_EQ(spec.options.size(), 2);
    EXPECT_EQ(spec.options[0].key, QStringLiteral("yes"));
    EXPECT_EQ(spec.options[0].label, QStringLiteral("Yes"));
    EXPECT_EQ(spec.options[1].key, QStringLiteral("no"));
}

TEST(GuardAskHelpers, TwoOptionPromptTakesKindAndBothKeys)
{
    const PromptSpec spec = twoOptionPrompt(PromptSpec::UnlessPay, 1, QStringLiteral("Pay?"), QStringLiteral("pay"),
                                            QStringLiteral("decline"));
    EXPECT_EQ(spec.kind, PromptSpec::UnlessPay);
    ASSERT_EQ(spec.options.size(), 2);
    EXPECT_EQ(spec.options[0].key, QStringLiteral("pay"));
    EXPECT_EQ(spec.options[0].label, QStringLiteral("pay"));
    EXPECT_EQ(spec.options[1].key, QStringLiteral("decline"));
}

TEST(GuardAskHelpers, AskYesNoIsEmptyWhileAskedAndReadsTheAnswer)
{
    EffectPlanContext ctx;
    QString answer;
    bool answered = false;
    ctx.ask = [&](const PromptSpec &, QStringList &keys) {
        if (answered) {
            keys = {answer};
        }
        return answered;
    };
    const PromptSpec spec = confirmPrompt(0, QStringLiteral("?"));
    EXPECT_FALSE(effectsupport::askYesNo(ctx, spec).has_value());
    answered = true;
    answer = QStringLiteral("yes");
    EXPECT_EQ(effectsupport::askYesNo(ctx, spec), std::optional<bool>(true));
    answer = QStringLiteral("no");
    EXPECT_EQ(effectsupport::askYesNo(ctx, spec), std::optional<bool>(false));
}

TEST(GuardAskHelpers, RefuseResolveReturnsTheReasonAndNoticeCarriesIt)
{
    EXPECT_EQ(gaplog::refuseResolve(nullptr, QStringLiteral("Card"), QStringLiteral("Draw"), QStringLiteral("why")),
              QStringLiteral("why"));
    const Event_GameLogNotice notice =
        gaplog::resolveRefusedNotice(7, QStringLiteral("Card"), QStringLiteral("table"), QStringLiteral("why"));
    EXPECT_EQ(notice.notice_type(), Event_GameLogNotice::RESOLVE_REFUSED);
    EXPECT_EQ(notice.card_id(), 7);
    EXPECT_EQ(notice.card_name(), "Card");
    EXPECT_EQ(notice.reason(), "why");
}

} // namespace
