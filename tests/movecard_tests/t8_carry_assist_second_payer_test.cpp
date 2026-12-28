/** @file t8_carry_assist_second_payer_test.cpp
 *  @brief Assist (CR 702.132): the keyword line is fully read, the caster is asked which player helps, that player is
 *         asked how much generic mana they pay, and the share comes out of their own pool. Made-up cards.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/cost_payment.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/turn_history.h>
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

// A spell with a required extra cost the server can't read (Blight is not automated yet): it can't know which one
// the caster takes, so it must not charge the printed cost silently. (A choice the server can read is asked at cast
// instead: see t8_560_required_extra_cost_ask_which_cost_at_test.cpp.)
const char *kScripts[][2] = {
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"assist", "Name:Test Choice Cost\nManaCost:2 B\nTypes:Sorcery\nK:Assist\n"
               "A:SP$ Destroy | ValidTgts$ Creature | TgtPrompt$ Select target creature\n"},
    {"zeroassist", "Name:Test Zero Assist\nManaCost:B\nTypes:Sorcery\nK:Assist\nA:SP$ Draw | NumCards$ 1\n"},
    {"medallion", "Name:Test Medallion\nManaCost:2\nTypes:Artifact\n"
                  "S:Mode$ ReduceCost | ValidCard$ Card | Type$ Spell | Activator$ You | Amount$ 1\n"},
    // The same printed cost without the keyword: the server prices it and pays it by itself.
    {"plain", "Name:Test Plain Cost\nManaCost:B\nTypes:Sorcery\nA:SP$ Draw | NumCards$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Choice Cost", "Test Plain Cost", "Test Zero Assist", "Test Medallion"}) {
        for (int i = 0; i < 5; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

/// The server's reply to Command_PayCost, as the client reads it.
struct Paid
{
    Response::ResponseCode code = Response::RespInternalError;
    Response_PayCost response;
    bool hasResponse = false;

    [[nodiscard]] bool hasIssueContaining(const char *text) const
    {
        for (const std::string &issue : response.issues()) {
            if (QString::fromStdString(issue).contains(QLatin1String(text))) {
                return true;
            }
        }
        return false;
    }
};

/// What a payment sends along with the request.
struct Pay
{
    bool hasPayment = false;
    int b = 0;
};

class AssistAutoPayTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};
    ResponseContainer rc{0};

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
        game->setActivePhase(3); // first main phase: a sorcery may be cast
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to @p to; returns it.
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

    static int pool(Server_Player *player, const QString &name)
    {
        for (const Server_Counter *counter : player->getCounters()) {
            if (counter->getName() == name) {
                return counter->getCount();
            }
        }
        return -1;
    }

    static void setPool(Server_Player *player, const QString &name, int value)
    {
        for (Server_Counter *counter : player->getCounters()) {
            if (counter->getName() == name) {
                ASSERT_TRUE(counter->setCount(value) || counter->getCount() == value);
                return;
            }
        }
        ADD_FAILURE() << "no pool counter " << name.toStdString();
    }

    /// Command_PayCost for @p spell, reading the Response_PayCost back.
    static Paid pay(Server_Player *player, const Server_Card *spell, GameEventStorage &ges, const Pay &p = {})
    {
        Command_PayCost cmd;
        cmd.set_card_id(spell ? spell->getId() : 12345);
        if (p.hasPayment) {
            cmd.mutable_payment()->set_b(p.b);
        }
        ResponseContainer payRc(0);
        Paid result;
        result.code = player->cmdPayCost(cmd, payRc, ges);
        if (auto *re = dynamic_cast<Response_PayCost *>(payRc.getResponseExtension())) {
            result.response = *re;
            result.hasResponse = true;
        }
        return result;
    }

    static Response::ResponseCode undoMana(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoMana cmd;
        ResponseContainer undoRc(0);
        return player->cmdUndoMana(cmd, undoRc, ges);
    }

    /// Answers the two Assist prompts: @p helper is named by @p caster, who then pays @p amount of generic mana.
    void answerAssist(Server_Player *caster, Server_Player *helper, int amount, GameEventStorage &ges)
    {
        const PendingResolve *first = game->getPendingResolve();
        ASSERT_NE(first, nullptr) << "the caster is asked which player assists";
        EXPECT_EQ(first->responderId, caster->getPlayerId());
        int helperIndex = -1;
        for (int i = 0; i < first->spec.options.size(); ++i) {
            if (first->spec.options[i].key == QStringLiteral("p%1").arg(helper->getPlayerId())) {
                helperIndex = i;
            }
        }
        ASSERT_GE(helperIndex, 0);
        Command_PromptResponse named;
        named.set_prompt_id(first->promptId);
        named.add_option(helperIndex);
        ResponseContainer rc1(0);
        ASSERT_EQ(caster->cmdPromptResponse(named, rc1, ges), Response::RespOk);

        const PendingResolve *second = game->getPendingResolve();
        ASSERT_NE(second, nullptr) << "the helper is asked how much they pay";
        EXPECT_EQ(second->responderId, helper->getPlayerId());
        ASSERT_GT(second->spec.options.size(), amount);
        Command_PromptResponse payAmount;
        payAmount.set_prompt_id(second->promptId);
        payAmount.add_option(amount);
        ResponseContainer rc2(0);
        ASSERT_EQ(helper->cmdPromptResponse(payAmount, rc2, ges), Response::RespOk);
    }

    void payWithAssist(Server_Player *caster,
                       Server_Player *helper,
                       const Server_Card *spell,
                       int amount,
                       GameEventStorage &ges)
    {
        const Paid asked = pay(caster, spell, ges);
        ASSERT_EQ(asked.code, Response::RespOk);
        answerAssist(caster, helper, amount, ges);
        ASSERT_EQ(game->getPendingResolve(), nullptr);
    }

    static Response::ResponseCode run(Server_Player *player, const GameCommand &command)
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->processGameCommand(command, rc, ges);
    }

    static Response::ResponseCode castCard(Server_Player *player, const Server_Card *card)
    {
        GameCommand command;
        auto *move = command.MutableExtension(Command_MoveCard::ext);
        move->set_start_player_id(player->getPlayerId());
        move->set_start_zone(ZoneNames::HAND);
        move->set_target_player_id(player->getPlayerId());
        move->set_target_zone(ZoneNames::STACK);
        move->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        return run(player, command);
    }

    static Response::ResponseCode undoCast(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        return run(player, command);
    }
};

rules::FaceSupport supportFor(const char *text)
{
    const rules::CardScript script = rules::CardScript::parse(QString::fromLatin1(text));
    EXPECT_FALSE(script.faces.isEmpty());
    return rules::checkSupport(script.faces[0]);
}
} // namespace

TEST(AssistKeyword, IsReadWithNoPaymentReason)
{
    const rules::FaceSupport support = supportFor("Name:Test Huddle\n"
                                                  "ManaCost:2 U\n"
                                                  "Types:Sorcery\n"
                                                  "K:Assist\n"
                                                  "A:SP$ Draw | ValidTgts$ Player | TargetMin$ 2 | TargetMax$ 2\n"
                                                  "Oracle:Assist\\nTwo target players each draw a card.\n");
    ASSERT_EQ(support.keywordLines.size(), 1);
    EXPECT_TRUE(support.keywordLines[0].recognised);
    EXPECT_TRUE(support.keywordLines[0].parsed);
    EXPECT_TRUE(support.keywordLines[0].reasons.isEmpty());
}

TEST(AssistKeyword, ParameterisedLineIsAShapeProblem)
{
    const rules::FaceSupport support = supportFor("Name:Test Huddle\n"
                                                  "ManaCost:2 U\n"
                                                  "Types:Sorcery\n"
                                                  "K:Assist:3\n"
                                                  "A:SP$ Draw | Defined$ You\n"
                                                  "Oracle:x\n");
    ASSERT_EQ(support.keywordLines.size(), 1);
    EXPECT_TRUE(support.keywordLines[0].recognised);
    EXPECT_TRUE(support.keywordLines[0].reasons.contains(QStringLiteral("keyword:Assist.shape")));
}

TEST_F(AssistAutoPayTest, TheNamedPlayerPaysTheirShareFromTheirOwnPool)
{
    startGame();
    Server_Player *caster = players[0];
    Server_Player *helper = players[1];
    Server_Card *spell = put(caster, "Test Choice Cost", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    setPool(caster, "b", 1);
    setPool(helper, "r", 3);

    GameEventStorage ges;
    const Paid asked = pay(caster, spell, ges);
    ASSERT_EQ(asked.code, Response::RespOk);
    const PendingResolve *first = game->getPendingResolve();
    ASSERT_NE(first, nullptr) << "the caster is asked which player assists";
    EXPECT_EQ(first->responderId, caster->getPlayerId());
    int helperIndex = -1;
    for (int i = 0; i < first->spec.options.size(); ++i) {
        if (first->spec.options[i].key == QStringLiteral("p%1").arg(helper->getPlayerId())) {
            helperIndex = i;
        }
    }
    ASSERT_GE(helperIndex, 0);
    Command_PromptResponse named;
    named.set_prompt_id(first->promptId);
    named.add_option(helperIndex);
    ResponseContainer rc1(0);
    ASSERT_EQ(caster->cmdPromptResponse(named, rc1, ges), Response::RespOk);

    const PendingResolve *second = game->getPendingResolve();
    ASSERT_NE(second, nullptr) << "the helper is asked how much they pay";
    EXPECT_EQ(second->responderId, helper->getPlayerId());
    ASSERT_EQ(second->spec.options.size(), 3) << "0..generic part of the cost";
    EXPECT_EQ(pool(caster, "b"), 1) << "nothing is paid before the helper answers";
    Command_PromptResponse amount;
    amount.set_prompt_id(second->promptId);
    amount.add_option(2);
    ResponseContainer rc2(0);
    ASSERT_EQ(helper->cmdPromptResponse(amount, rc2, ges), Response::RespOk);

    EXPECT_EQ(pool(helper, "r"), 1) << "the helper paid {2}";
    EXPECT_EQ(pool(caster, "b"), 0) << "the caster paid the {B}";
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

TEST_F(AssistAutoPayTest, ChoosingNoHelperChargesTheCasterFullPrice)
{
    startGame();
    Server_Player *caster = players[0];
    Server_Card *spell = put(caster, "Test Choice Cost", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    setPool(caster, "b", 1);
    setPool(players[1], "r", 3);

    GameEventStorage ges;
    ASSERT_EQ(pay(caster, spell, ges).code, Response::RespOk);
    const PendingResolve *first = game->getPendingResolve();
    ASSERT_NE(first, nullptr);
    Command_PromptResponse none;
    none.set_prompt_id(first->promptId);
    ResponseContainer rc(0);
    // The pool is short, so the payment is refused: the answer itself is accepted but the cost is not paid.
    caster->cmdPromptResponse(none, rc, ges);

    EXPECT_EQ(pool(caster, "b"), 1) << "the pool is short of {2}{B}, so nothing is spent";
    EXPECT_EQ(pool(players[1], "r"), 3);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

TEST_F(AssistAutoPayTest, NoOneIsAskedWhenNobodyElseHasMana)
{
    startGame();
    Server_Player *caster = players[0];
    Server_Card *spell = put(caster, "Test Choice Cost", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    setPool(caster, "b", 3);

    GameEventStorage ges;
    const Paid paid = pay(caster, spell, ges);
    ASSERT_EQ(paid.code, Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(pool(caster, "b"), 0) << "paid in full by the caster";
}

TEST_F(AssistAutoPayTest, ASpellWithNoGenericCostIsPaidWithoutAPromptEvenIfSomeoneCouldHelp)
{
    startGame();
    Server_Player *caster = players[0];
    Server_Card *spell = put(caster, "Test Zero Assist", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    setPool(caster, "b", 1);
    setPool(players[1], "r", 3);

    GameEventStorage ges;
    const Paid paid = pay(caster, spell, ges);
    ASSERT_EQ(paid.code, Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "no generic mana, so nobody is asked";
    EXPECT_EQ(pool(caster, "b"), 0) << "paid by itself";
    EXPECT_EQ(pool(players[1], "r"), 3);
}

TEST_F(AssistAutoPayTest, TheHelperMayOnlyPayWhatIsLeftOfTheGenericCostAfterAReduction)
{
    startGame();
    Server_Player *caster = players[0];
    Server_Player *helper = players[1];
    ASSERT_NE(put(caster, "Test Medallion"), nullptr);
    Server_Card *spell = put(caster, "Test Choice Cost", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    setPool(caster, "b", 1);
    setPool(helper, "r", 3);

    GameEventStorage ges;
    ASSERT_EQ(pay(caster, spell, ges).code, Response::RespOk);
    const PendingResolve *first = game->getPendingResolve();
    ASSERT_NE(first, nullptr);
    int helperIndex = -1;
    for (int i = 0; i < first->spec.options.size(); ++i) {
        if (first->spec.options[i].key == QStringLiteral("p%1").arg(helper->getPlayerId())) {
            helperIndex = i;
        }
    }
    ASSERT_GE(helperIndex, 0);
    Command_PromptResponse named;
    named.set_prompt_id(first->promptId);
    named.add_option(helperIndex);
    ResponseContainer rc1(0);
    ASSERT_EQ(caster->cmdPromptResponse(named, rc1, ges), Response::RespOk);

    const PendingResolve *second = game->getPendingResolve();
    ASSERT_NE(second, nullptr);
    EXPECT_EQ(second->spec.options.size(), 2) << "the cost is {1}{B} after the reduction: 0..1";
}

TEST_F(AssistAutoPayTest, PayWithHelperThenUndoManaRestoresBothPools)
{
    startGame();
    Server_Player *caster = players[0];
    Server_Player *helper = players[1];
    Server_Card *spell = put(caster, "Test Choice Cost", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    setPool(caster, "b", 1);
    setPool(helper, "r", 3);

    GameEventStorage ges;
    payWithAssist(caster, helper, spell, 2, ges);
    ASSERT_EQ(pool(caster, "b"), 0);
    ASSERT_EQ(pool(helper, "r"), 1);

    GameEventStorage undoGes;
    ASSERT_EQ(undoMana(caster, undoGes), Response::RespOk);
    EXPECT_EQ(pool(caster, "b"), 1) << "the caster's payment is back";
    EXPECT_EQ(pool(helper, "r"), 3) << "the helper's share is back";
}

TEST_F(AssistAutoPayTest, UndoCastWithHelperRestoresBothPools)
{
    startGame();
    Server_Player *caster = players[0];
    Server_Player *helper = players[1];
    Server_Card *spell = put(caster, "Test Choice Cost", ZoneNames::HAND);
    ASSERT_NE(spell, nullptr);
    setPool(caster, "b", 1);
    setPool(helper, "r", 3);

    ASSERT_EQ(castCard(caster, spell), Response::RespOk);
    ASSERT_EQ(spell->getZone()->getName(), ZoneNames::STACK);
    GameEventStorage ges;
    payWithAssist(caster, helper, spell, 2, ges);
    ASSERT_EQ(pool(caster, "b"), 0);
    ASSERT_EQ(pool(helper, "r"), 1);

    ASSERT_EQ(undoCast(caster), Response::RespOk);
    EXPECT_TRUE(zone(caster, ZoneNames::HAND)->getCards().contains(spell)) << "the spell is back in hand";
    EXPECT_EQ(pool(caster, "b"), 1) << "the caster's payment is back";
    EXPECT_EQ(pool(helper, "r"), 3) << "the helper's share is back";
}

TEST_F(AssistAutoPayTest, HelperPersistentManaIsCountedDownAndRestoredOnUndo)
{
    startGame();
    Server_Player *caster = players[0];
    Server_Player *helper = players[1];
    Server_Card *spell = put(caster, "Test Choice Cost", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    setPool(caster, "b", 1);
    setPool(helper, "r", 2);
    const int red = rules::ManaPool::indexOf(QLatin1Char('R'));
    helper->addPersistentMana(red, 2);
    ASSERT_EQ(helper->getPersistentMana().at(red), 2);

    GameEventStorage ges;
    payWithAssist(caster, helper, spell, 2, ges);
    EXPECT_EQ(pool(helper, "r"), 0);
    EXPECT_EQ(helper->getPersistentMana().at(red), 0) << "the helper's persistent mana is counted down";

    GameEventStorage undoGes;
    ASSERT_EQ(undoMana(caster, undoGes), Response::RespOk);
    EXPECT_EQ(pool(helper, "r"), 2);
    EXPECT_EQ(helper->getPersistentMana().at(red), 2) << "undo restores the helper's persistent mana";
}

TEST_F(AssistAutoPayTest, ManaSpentToCastCountsTheHelpersMana)
{
    startGame();
    Server_Player *caster = players[0];
    Server_Player *helper = players[1];
    Server_Card *spell = put(caster, "Test Choice Cost", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    setPool(caster, "b", 1);
    setPool(helper, "r", 3);

    GameEventStorage ges;
    payWithAssist(caster, helper, spell, 2, ges);
    const std::shared_ptr<const rules::TurnHistory> history = game->getTurnHistory();
    ASSERT_NE(history, nullptr);
    EXPECT_EQ(history->manaSpentCastingSpells.value(caster->getPlayerId(), 0), 1);
    EXPECT_EQ(history->manaSpentCastingSpells.value(helper->getPlayerId(), 0), 2)
        << "the helper's mana counts as spent to cast the spell";
    EXPECT_EQ(spell->getManaSpent(), (QList<int>{0, 0, 1, 2, 0, 0}))
        << "the spell's total mana spent includes the helper's share";

    GameEventStorage undoGes;
    ASSERT_EQ(undoMana(caster, undoGes), Response::RespOk);
    const std::shared_ptr<const rules::TurnHistory> afterUndo = game->getTurnHistory();
    ASSERT_NE(afterUndo, nullptr);
    EXPECT_EQ(afterUndo->manaSpentCastingSpells.value(caster->getPlayerId(), 0), 0);
    EXPECT_EQ(afterUndo->manaSpentCastingSpells.value(helper->getPlayerId(), 0), 0);
    EXPECT_TRUE(spell->getManaSpent().isEmpty());
}
