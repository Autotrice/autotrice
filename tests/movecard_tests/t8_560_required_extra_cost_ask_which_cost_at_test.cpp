/** @file t8_560_required_extra_cost_ask_which_cost_at_test.cpp
 *  @brief T8-560 (block 17b): `K:AlternateAdditionalCost` is a required additional cost with a choice: the server
 *         asks which option as the spell is cast, records it on the spell, and charges it with the payment (its pick
 *         part included). Undo gives back the mana and the card as one unit.
 *         Uses made-up scripts only.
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
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/alt_cast_spec.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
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

// Made-up cards, shaped like the ones the design note names.
const char *kScripts[][2] = {
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"swamp", "Name:Swamp\nTypes:Basic Land Swamp\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    // Bone Shards: discard a card or sacrifice a creature, destroy target creature.
    {"bone_shards", "Name:Test Bone Shards\nManaCost:B\nTypes:Sorcery\n"
                    "K:AlternateAdditionalCost:Discard<1/Card>:Sac<1/Creature>\n"
                    "A:SP$ Destroy | ValidTgts$ Creature | TgtPrompt$ Select target creature\n"},
    // Bayou Groff: sacrifice a creature or pay {3}.
    {"bayou_groff", "Name:Test Bayou Groff\nManaCost:G\nTypes:Creature Plant\nPT:5/4\n"
                    "K:AlternateAdditionalCost:Sac<1/Creature>:3\n"},
    // Dusk Mangler: three options, one of them life.
    {"dusk_mangler", "Name:Test Dusk Mangler\nManaCost:5 B B\nTypes:Creature Horror\nPT:5/4\n"
                     "K:AlternateAdditionalCost:Sac<1/Creature>:Discard<1/Card>:PayLife<4>\n"},
    // Minion Missile: sacrifice a creature or pay {3}.
    {"minion_missile", "Name:Test Minion Missile\nManaCost:2 B\nTypes:Sorcery\n"
                       "K:AlternateAdditionalCost:Sac<1/Creature>:3\n"
                       "A:SP$ Draw | NumCards$ 1\n"},
    // An option the server can't pay yet: the whole choice stays manual and loud.
    {"blight_cost", "Name:Test Blight Cost\nManaCost:B\nTypes:Sorcery\n"
                    "K:AlternateAdditionalCost:Blight<2>:1 B\nA:SP$ Draw | NumCards$ 1\n"},
    // Two pick parts in one option: never paid with one of them dropped.
    {"two_picks", "Name:Test Two Picks\nManaCost:B\nTypes:Sorcery\n"
                  "K:AlternateAdditionalCost:Sac<1/Creature> Discard<1/Card>:1 B\nA:SP$ Draw | NumCards$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bone Shards", "Test Bayou Groff", "Test Dusk Mangler", "Test Minion Missile",
                             "Test Blight Cost", "Test Two Picks"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
        deck.addCard("Swamp", "main");
    }
    for (int i = 0; i < 8; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

/// The server's reply to Command_PayCost, as the client reads it.
struct Paid
{
    Response::ResponseCode code = Response::RespInternalError;
    Response_PayCost response;
    bool hasResponse = false;

    [[nodiscard]] bool hasReason(const char *codeName) const
    {
        for (const std::string &reason : response.reasons()) {
            if (reason == codeName) {
                return true;
            }
        }
        return false;
    }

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

Event_PromptRequest requestOf(const GameEventStorage &ges)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_PromptRequest::ext) &&
            !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
            return event.GetExtension(Event_PromptRequest::ext);
        }
    }
    return {};
}

QString refusalOf(const GameEventStorage &ges)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext)) {
            const auto &notice = event.GetExtension(Event_GameLogNotice::ext);
            if (notice.notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                return QString::fromStdString(notice.reason());
            }
        }
    }
    return {};
}

class T8560RequiredExtraCostAskWhichCostAtTest : public ::testing::Test
{
protected:
    QuietRng testRng;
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
        keepAllOpeningHands(game);
        game->setActivePhase(3); // first main phase: a sorcery-speed cast is allowed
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

    /// Casts @p name from hand: moves it onto the stack and opens its cast choices.
    Server_Card *castFromHand(Server_Player *player, const QString &name, GameEventStorage &ges)
    {
        Server_Card *inHand = nullptr;
        for (Server_Card *card : zone(player, ZoneNames::HAND)->getCards()) {
            if (card->getName() == name) {
                inHand = card;
                break;
            }
        }
        if (!inHand) {
            inHand = put(player, name, ZoneNames::HAND);
        }
        EXPECT_NE(inHand, nullptr);
        if (!inHand) {
            return nullptr;
        }
        Server_CardZone *stack = zone(player, ZoneNames::STACK);
        const QList<Server_Card *> before = stack->getCards();
        CardToMove move;
        move.set_card_id(inHand->getId());
        EXPECT_EQ(player->moveCard(ges, zone(player, ZoneNames::HAND), {&move}, stack, stack->getCards().size(), 0),
                  Response::RespOk);
        game->openCastChoices(ges);
        for (Server_Card *card : stack->getCards()) {
            if (!before.contains(card)) {
                return card;
            }
        }
        ADD_FAILURE() << "cast card not on stack";
        return nullptr;
    }

    static Response::ResponseCode
    answer(Server_Player *player, uint32_t promptId, const QList<unsigned> &options, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (unsigned option : options) {
            cmd.add_option(option);
        }
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    static Response::ResponseCode cancelPrompt(Server_Player *player, uint32_t promptId, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        cmd.set_cancel(true);
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    /// Answers the open prompt with @p options.
    Response::ResponseCode answerOpen(Server_Player *player, const QList<unsigned> &options)
    {
        const PendingResolve *pending = game->getPendingResolve();
        EXPECT_NE(pending, nullptr);
        if (!pending) {
            return Response::RespContextError;
        }
        GameEventStorage ges;
        return answer(player, pending->promptId, options, ges);
    }

    /// The index of the open prompt's option that is card @p cardId (-1 when none is).
    int optionOfCard(int cardId) const
    {
        const PendingResolve *pending = game->getPendingResolve();
        if (!pending) {
            return -1;
        }
        for (int i = 0; i < pending->spec.options.size(); ++i) {
            if (pending->spec.options[i].cardId == cardId) {
                return i;
            }
        }
        return -1;
    }

    static Paid pay(Server_Player *player, const Server_Card *spell, GameEventStorage &ges)
    {
        Command_PayCost cmd;
        cmd.set_card_id(spell ? spell->getId() : 12345);
        ResponseContainer rc(0);
        Paid out;
        out.code = player->cmdPayCost(cmd, rc, ges);
        if (auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension())) {
            out.response = *re;
            out.hasResponse = true;
        }
        return out;
    }

    static Response::ResponseCode undoMana(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoMana cmd;
        ResponseContainer rc(0);
        return player->cmdUndoMana(cmd, rc, ges);
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static void arrowToCard(Server_Player *player, const Server_Card *from, const Server_Card *to)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(from->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(from->getId());
        cmd.set_target_player_id(to->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(to->getZone()->getName().toStdString());
        cmd.set_target_card_id(to->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(player->cmdCreateArrow(cmd, rc, ges), Response::RespOk);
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

    static void setPool(Server_Player *player, int w, int u, int b, int r, int g)
    {
        const QMap<QString, int> values{{"w", w}, {"u", u}, {"b", b}, {"r", r}, {"g", g}};
        for (Server_Counter *counter : player->getCounters()) {
            if (values.contains(counter->getName())) {
                counter->setCount(values.value(counter->getName()));
            }
        }
    }

    static int handSize(Server_Player *player)
    {
        return zone(player, ZoneNames::HAND)->getCards().size();
    }
};

// The choice is asked as the spell is cast, before any payment; the payment refuses until it is answered.
TEST_F(T8560RequiredExtraCostAskWhichCostAtTest, CastAsksWhichAdditionalCostAndPayRefusesUntilAnswered)
{
    startGame();
    Server_Player *p = players[0];
    Server_Player *opp = players[1];
    Server_Card *target = put(opp, "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(target, nullptr);

    GameEventStorage castGes;
    Server_Card *spell = castFromHand(p, "Test Bone Shards", castGes);
    ASSERT_NE(spell, nullptr);
    const Event_PromptRequest ask = requestOf(castGes);
    ASSERT_EQ(ask.prompt().kind(), ServerInfo_Prompt::PICK_MODE);
    ASSERT_EQ(ask.prompt().options_size(), 2);
    EXPECT_EQ(ask.prompt().min(), 1u);
    EXPECT_EQ(ask.prompt().max(), 1u);
    EXPECT_TRUE(QString::fromStdString(ask.prompt().options(0).label()).contains("Discard"));
    EXPECT_TRUE(QString::fromStdString(ask.prompt().options(1).label()).contains("Sac"));
    EXPECT_EQ(spell->getExtraCostChoice(), -1);

    // Paying before the choice is refused, loudly, and nothing leaves the pool.
    setPool(p, 0, 0, 1, 0, 0);
    GameEventStorage earlyPayGes;
    const Paid earlyPay = pay(p, spell, earlyPayGes);
    ASSERT_TRUE(earlyPay.hasResponse);
    EXPECT_EQ(earlyPay.response.status(), Response_PayCost::UNSUPPORTED);
    EXPECT_FALSE(earlyPay.response.paid());
    EXPECT_TRUE(earlyPay.hasReason("cost:extra-choice"));
    EXPECT_TRUE(earlyPay.hasIssueContaining("choose the additional cost first"));
    EXPECT_EQ(pool(p, "b"), 1) << "no mana is spent before the extra cost is chosen";

    // Resolving before the choice is refused too.
    arrowToCard(p, spell, target);
    GameEventStorage earlyResGes;
    EXPECT_NE(resolve(p, spell, earlyResGes), Response::RespOk);
    EXPECT_TRUE(refusalOf(earlyResGes).contains("choose the additional cost first"));

    // Answer "Discard a card": recorded on the spell, shown in its annotation, and no mode question follows.
    GameEventStorage ansGes;
    ASSERT_EQ(answer(p, ask.prompt().prompt_id(), {0}, ansGes), Response::RespOk);
    EXPECT_EQ(spell->getExtraCostChoice(), 0);
    EXPECT_TRUE(spell->getAnnotation().contains("Chosen additional cost:"));
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

// The discard option is charged (its pick part paid) and one undo gives back the mana and the discarded card.
TEST_F(T8560RequiredExtraCostAskWhichCostAtTest, DiscardOptionIsChargedAndUndoneAsOneUnit)
{
    startGame();
    Server_Player *p = players[0];
    Server_Player *opp = players[1];
    Server_Card *target = put(opp, "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(target, nullptr);
    Server_Card *discarded = put(p, "Swamp", ZoneNames::HAND);
    ASSERT_NE(discarded, nullptr);
    const int discardedId = discarded->getId();

    GameEventStorage castGes;
    Server_Card *spell = castFromHand(p, "Test Bone Shards", castGes);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ansGes;
    ASSERT_EQ(answer(p, requestOf(castGes).prompt().prompt_id(), {0}, ansGes), Response::RespOk);

    setPool(p, 0, 0, 1, 0, 0);
    const int hand = handSize(p);
    GameEventStorage payGes;
    const Paid notYet = pay(p, spell, payGes);
    ASSERT_TRUE(notYet.hasResponse);
    EXPECT_FALSE(notYet.response.paid());
    const PendingResolve *pick = game->getPendingResolve();
    ASSERT_NE(pick, nullptr);
    EXPECT_EQ(pick->spec.kind, PromptSpec::PickCards);
    const int index = optionOfCard(discardedId);
    ASSERT_GE(index, 0);
    EXPECT_EQ(handSize(p), hand) << "nothing moves before the pick is answered";
    ASSERT_EQ(answerOpen(p, {unsigned(index)}), Response::RespOk);
    EXPECT_EQ(pool(p, "b"), 0);
    EXPECT_EQ(handSize(p), hand - 1);
    EXPECT_NE(zone(p, ZoneNames::GRAVE)->getCard(discardedId), nullptr);

    // One undo: the mana and the discarded card come back.
    GameEventStorage undoGes;
    ASSERT_EQ(undoMana(p, undoGes), Response::RespOk);
    EXPECT_EQ(pool(p, "b"), 1);
    EXPECT_EQ(handSize(p), hand);
    EXPECT_NE(zone(p, ZoneNames::HAND)->getCard(discardedId), nullptr);

    // Pay it again, then resolve: the target is destroyed.
    GameEventStorage payAgainGes;
    ASSERT_FALSE(pay(p, spell, payAgainGes).response.paid());
    const int again = optionOfCard(discardedId);
    ASSERT_GE(again, 0);
    ASSERT_EQ(answerOpen(p, {unsigned(again)}), Response::RespOk);
    arrowToCard(p, spell, target);
    GameEventStorage resGes;
    ASSERT_EQ(resolve(p, spell, resGes), Response::RespOk) << refusalOf(resGes).toStdString();
    EXPECT_EQ(zone(opp, ZoneNames::TABLE)->getCard(target->getId()), nullptr);
}

// The {3} option is added to the printed cost, and the plan charges the total.
TEST_F(T8560RequiredExtraCostAskWhichCostAtTest, ManaOptionIsChargedWithThePrintedCost)
{
    startGame();
    Server_Player *p = players[0];

    GameEventStorage castGes;
    Server_Card *spell = castFromHand(p, "Test Bayou Groff", castGes);
    ASSERT_NE(spell, nullptr);
    const Event_PromptRequest ask = requestOf(castGes);
    ASSERT_EQ(ask.prompt().kind(), ServerInfo_Prompt::PICK_MODE);
    ASSERT_EQ(ask.prompt().options_size(), 2);
    EXPECT_EQ(QString::fromStdString(ask.prompt().options(1).label()), "Pay {3}");
    GameEventStorage ansGes;
    ASSERT_EQ(answer(p, ask.prompt().prompt_id(), {1}, ansGes), Response::RespOk);
    EXPECT_EQ(spell->getExtraCostChoice(), 1);

    setPool(p, 3, 0, 0, 0, 1); // {G} + {3} = 3 G: 3 generic and one G
    GameEventStorage payGes;
    const Paid paid = pay(p, spell, payGes);
    ASSERT_TRUE(paid.hasResponse);
    EXPECT_TRUE(paid.response.paid()) << paid.response.DebugString();
    EXPECT_EQ(paid.response.cost(), "3 G");
    EXPECT_EQ(pool(p, "w") + pool(p, "g"), 0);
}

// Three options are offered, and the life one is charged as life.
TEST_F(T8560RequiredExtraCostAskWhichCostAtTest, ThreeOptionsAndTheLifeOptionIsCharged)
{
    startGame();
    Server_Player *p = players[0];

    GameEventStorage castGes;
    Server_Card *spell = castFromHand(p, "Test Dusk Mangler", castGes);
    ASSERT_NE(spell, nullptr);
    const Event_PromptRequest ask = requestOf(castGes);
    ASSERT_EQ(ask.prompt().kind(), ServerInfo_Prompt::PICK_MODE);
    ASSERT_EQ(ask.prompt().options_size(), 3);
    EXPECT_TRUE(QString::fromStdString(ask.prompt().options(0).label()).contains("Sac"));
    EXPECT_TRUE(QString::fromStdString(ask.prompt().options(1).label()).contains("Discard"));
    EXPECT_TRUE(QString::fromStdString(ask.prompt().options(2).label()).startsWith("Pay "));
    GameEventStorage ansGes;
    ASSERT_EQ(answer(p, ask.prompt().prompt_id(), {2}, ansGes), Response::RespOk);

    setPool(p, 0, 0, 7, 0, 0); // 5 B B
    const int life = p->getLifeTotal();
    GameEventStorage payGes;
    const Paid paid = pay(p, spell, payGes);
    ASSERT_TRUE(paid.hasResponse);
    EXPECT_TRUE(paid.response.paid()) << paid.response.DebugString();
    EXPECT_EQ(pool(p, "b"), 0);
    EXPECT_EQ(p->getLifeTotal(), life - 4);
}

// No answer: the payment is refused with the same words as the resolve, and the pool is untouched.
TEST_F(T8560RequiredExtraCostAskWhichCostAtTest, NoAnswerIsRefusedWithChooseTheAdditionalCostFirst)
{
    startGame();
    Server_Player *p = players[0];

    GameEventStorage castGes;
    Server_Card *spell = castFromHand(p, "Test Minion Missile", castGes);
    ASSERT_NE(spell, nullptr);
    EXPECT_NE(game->getPendingResolve(), nullptr);
    setPool(p, 0, 0, 3, 0, 0);
    GameEventStorage payGes;
    const Paid refused = pay(p, spell, payGes);
    ASSERT_TRUE(refused.hasResponse);
    EXPECT_EQ(refused.response.status(), Response_PayCost::UNSUPPORTED);
    EXPECT_FALSE(refused.response.paid());
    EXPECT_TRUE(refused.hasReason("cost:extra-choice"));
    EXPECT_TRUE(refused.hasIssueContaining("choose the additional cost first"));
    EXPECT_EQ(pool(p, "b"), 3);

    // Cancelling the question leaves it unanswered: still refused, never paid silently.
    GameEventStorage cancelGes;
    ASSERT_EQ(cancelPrompt(p, game->getPendingResolve()->promptId, cancelGes), Response::RespOk);
    EXPECT_EQ(spell->getExtraCostChoice(), -1);
    GameEventStorage payAgainGes;
    EXPECT_FALSE(pay(p, spell, payAgainGes).response.paid());
}

// An option the server can't pay (Blight) keeps the whole choice manual: the cost stop stays, loudly.
TEST_F(T8560RequiredExtraCostAskWhichCostAtTest, AnUnsupportedOptionStaysManualAndLoud)
{
    startGame();
    Server_Player *p = players[0];

    GameEventStorage castGes;
    Server_Card *spell = castFromHand(p, "Test Blight Cost", castGes);
    ASSERT_NE(spell, nullptr);
    EXPECT_EQ(requestOf(castGes).prompt().prompt_id(), 0u) << "no question: the option can't be paid";
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    setPool(p, 0, 0, 1, 0, 0);
    GameEventStorage payGes;
    const Paid stopped = pay(p, spell, payGes);
    ASSERT_TRUE(stopped.hasResponse);
    EXPECT_FALSE(stopped.response.paid());
    EXPECT_TRUE(stopped.hasIssueContaining("cost may be changed"));
    EXPECT_EQ(pool(p, "b"), 1);
}

// The parser: one option per cost field, and the shapes the server must not pay.
TEST(T8560ExtraCostChoice, ParsesTheOptionsAndMarksTheUnpayableOnes)
{
    const auto faceOf = [](const char *keyword) {
        const QString text =
            QStringLiteral("Name:Test\nManaCost:B\nTypes:Sorcery\nK:%1\n").arg(QString::fromLatin1(keyword));
        return rules::CardScript::parse(text).faces[0];
    };
    const rules::ExtraCostChoice two =
        rules::ExtraCostChoice::forFace(faceOf("AlternateAdditionalCost:Discard<1/Card>:1 B"));
    EXPECT_TRUE(two.has);
    EXPECT_TRUE(two.isSupported());
    ASSERT_EQ(two.options.size(), 2);
    EXPECT_NE(two.options[0].part(QStringLiteral("Discard")), nullptr);
    EXPECT_EQ(two.options[1].mana.genericAmount() + two.options[1].mana.coloredCount(QLatin1Char('B')), 2);

    const rules::ExtraCostChoice three =
        rules::ExtraCostChoice::forFace(faceOf("AlternateAdditionalCost:Sac<1/Creature>:Discard<1/Card>:PayLife<4>"));
    EXPECT_TRUE(three.isSupported());
    EXPECT_EQ(three.options.size(), 3);

    const rules::ExtraCostChoice blight =
        rules::ExtraCostChoice::forFace(faceOf("AlternateAdditionalCost:Blight<2>:1 B"));
    EXPECT_FALSE(blight.isSupported());
    EXPECT_TRUE(blight.reasons.join(QLatin1Char(' ')).contains("cost:Blight"));

    const rules::ExtraCostChoice twoPicks =
        rules::ExtraCostChoice::forFace(faceOf("AlternateAdditionalCost:Sac<1/Creature> Discard<1/Card>:1 B"));
    EXPECT_FALSE(twoPicks.isSupported());
    EXPECT_TRUE(twoPicks.reasons.join(QLatin1Char(' ')).contains("cost:two-picks"));

    const rules::ExtraCostChoice missing = rules::ExtraCostChoice::forFace(faceOf("Kicker:1"));
    EXPECT_FALSE(missing.has);
    EXPECT_FALSE(missing.isSupported());
}

} // namespace
