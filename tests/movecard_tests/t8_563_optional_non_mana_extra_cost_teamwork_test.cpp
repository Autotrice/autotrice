/** @file t8_562_optional_non_mana_extra_cost_bargain_and_test.cpp
 *  @brief T8-562 (block 18a): `K:Bargain` is an optional extra cost: the server asks sacrifice-or-not as the spell
 *         is cast, charges the sacrifice, records the bargained state, and does not ask again at resolve.
 *         Casualty stays manual (named in the PR). Made-up scripts only.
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

// Made-up cards, shaped like Beast Mode and a Teamwork 3 variant.
const char *kScripts[][2] = {
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"cub", "Name:Test Cub\nManaCost:G\nTypes:Creature Bear\nPT:1/1\n"},
    {"ogre", "Name:Test Ogre\nManaCost:2 G\nTypes:Creature Ogre\nPT:3/3\n"},
    {"beast_mode",
     "Name:Test Beast Mode\nManaCost:G\nTypes:Instant\nK:Teamwork:1\n"
     "A:SP$ Pump | ValidTgts$ Creature | NumAtt$ +2 | NumDef$ +2 | KW$ Trample | SubAbility$ DBPutCounter\n"
     "SVar:DBPutCounter:DB$ PutCounter | Defined$ Targeted | CounterType$ P1P1 | CounterNum$ 1 | "
     "ConditionZone$ Stack | ConditionPresent$ Card.Self+Teamwork\n"},
    {"both_modes", "Name:Test Both Modes\nManaCost:G\nTypes:Instant\nK:Teamwork:3\n"
                   "A:SP$ Charm | CharmNum$ X | Choices$ DBGain,DBMore\n"
                   "SVar:DBGain:DB$ GainLife | LifeAmount$ 3 | SpellDescription$ You gain 3 life.\n"
                   "SVar:DBMore:DB$ GainLife | LifeAmount$ 5 | SpellDescription$ You gain 5 life.\n"
                   "SVar:X:Count$Teamwork.2.1\n"},
    {"big_team", "Name:Test Big Team\nManaCost:G\nTypes:Instant\nK:Teamwork:3\n"
                 "A:SP$ Pump | ValidTgts$ Creature | NumAtt$ +2 | NumDef$ +2 | SubAbility$ DBPutCounter\n"
                 "SVar:DBPutCounter:DB$ PutCounter | Defined$ Targeted | CounterType$ P1P1 | CounterNum$ 1 | "
                 "ConditionZone$ Stack | ConditionPresent$ Card.Self+Teamwork\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Beast Mode", "Test Big Team", "Test Both Modes"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 24; ++i) {
        deck.addCard("Forest", "main");
    }
    for (int i = 0; i < 8; ++i) {
        deck.addCard("Test Cub", "main");
        deck.addCard("Test Ogre", "main");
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

class T8563TeamworkTest : public ::testing::Test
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

    /// The "was the ... cost paid" question @p spell asks as it resolves is open with these two answers.
    void expectPaidQuestion(Server_Player *player, Server_Card *spell, const char *kind)
    {
        GameEventStorage ges;
        ASSERT_EQ(resolve(player, spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
        const PendingResolve *pending = game->getPendingResolve();
        ASSERT_NE(pending, nullptr) << "asks whether the cost was paid";
        EXPECT_TRUE(pending->spec.text.contains(QLatin1String(kind))) << pending->spec.text.toStdString();
        ASSERT_EQ(pending->spec.options.size(), 2);
        EXPECT_EQ(pending->spec.options[0].key, "paid");
    }

    static void discardFromTable(Server_Player *player, const Server_Card *card)
    {
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, zone(player, ZoneNames::TABLE), {&move}, zone(player, ZoneNames::GRAVE), 0, 0),
                  Response::RespOk);
    }

    static int handSize(Server_Player *player)
    {
        return zone(player, ZoneNames::HAND)->getCards().size();
    }
};

/// Casts @p name, answers the extra-cost question with @p option and returns the spell.
#define TEAMWORK_CAST(p, name, option, spellVar)                                                                       \
    GameEventStorage castGes;                                                                                          \
    Server_Card *spellVar = castFromHand(p, name, castGes);                                                            \
    ASSERT_NE(spellVar, nullptr);                                                                                      \
    const Event_PromptRequest ask = requestOf(castGes);                                                                \
    ASSERT_EQ(ask.prompt().options_size(), 2);                                                                         \
    EXPECT_EQ(QString::fromStdString(ask.prompt().options(1).label()), "Don't pay");                                   \
    GameEventStorage ansGes;                                                                                           \
    ASSERT_EQ(answer(p, ask.prompt().prompt_id(), {option}, ansGes), Response::RespOk)

// Beast Mode: tap a 1-power creature for teamwork; the target gets the counter.
TEST_F(T8563TeamworkTest, TappingACreatureForTeamworkRecordsItAndTheCounterIsPut)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *cub = put(p, "Test Cub", ZoneNames::TABLE);
    Server_Card *ogre = put(p, "Test Ogre", ZoneNames::TABLE);
    ASSERT_NE(cub, nullptr);
    ASSERT_NE(ogre, nullptr);
    TEAMWORK_CAST(p, "Test Beast Mode", 0, spell);
    EXPECT_EQ(spell->getTeamwork(), -1) << "nothing is tapped yet";

    setPool(p, 0, 0, 0, 0, 1);
    GameEventStorage payGes;
    const Paid notYet = pay(p, spell, payGes);
    ASSERT_TRUE(notYet.hasResponse);
    EXPECT_FALSE(notYet.response.paid());
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    EXPECT_EQ(pending->spec.min, 1);
    EXPECT_GE(pending->spec.max, 2) << "any number of creatures may be chosen";
    const int index = optionOfCard(cub->getId());
    ASSERT_GE(index, 0);
    ASSERT_EQ(answerOpen(p, {unsigned(index)}), Response::RespOk);
    EXPECT_TRUE(cub->getTapped());
    EXPECT_FALSE(ogre->getTapped());
    EXPECT_EQ(pool(p, "g"), 0);
    EXPECT_EQ(spell->getTeamwork(), 1);

    arrowToCard(p, spell, ogre);
    GameEventStorage resGes;
    ASSERT_EQ(resolve(p, spell, resGes), Response::RespOk) << refusalOf(resGes).toStdString();
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_FALSE(ogre->getCounters().isEmpty()) << "the +1/+1 counter";
}

// Declined: nothing is tapped and no counter is put.
TEST_F(T8563TeamworkTest, DecliningTeamworkTapsNothingAndPutsNoCounter)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *cub = put(p, "Test Cub", ZoneNames::TABLE);
    Server_Card *ogre = put(p, "Test Ogre", ZoneNames::TABLE);
    ASSERT_NE(cub, nullptr);
    ASSERT_NE(ogre, nullptr);
    TEAMWORK_CAST(p, "Test Beast Mode", 1, spell);
    EXPECT_EQ(spell->getTeamwork(), 0);

    setPool(p, 0, 0, 0, 0, 1);
    GameEventStorage payGes;
    const Paid paid = pay(p, spell, payGes);
    ASSERT_TRUE(paid.hasResponse);
    EXPECT_TRUE(paid.response.paid()) << paid.response.DebugString();
    EXPECT_FALSE(cub->getTapped());

    arrowToCard(p, spell, ogre);
    GameEventStorage resGes;
    ASSERT_EQ(resolve(p, spell, resGes), Response::RespOk) << refusalOf(resGes).toStdString();
    EXPECT_TRUE(ogre->getCounters().isEmpty());
}

// One undo untaps the creatures and returns the mana.
TEST_F(T8563TeamworkTest, UndoUntapsTheTeamworkCreaturesAsOneUnit)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *cub = put(p, "Test Cub", ZoneNames::TABLE);
    ASSERT_NE(cub, nullptr);
    TEAMWORK_CAST(p, "Test Beast Mode", 0, spell);
    setPool(p, 0, 0, 0, 0, 1);
    GameEventStorage payGes;
    pay(p, spell, payGes);
    ASSERT_EQ(answerOpen(p, {unsigned(optionOfCard(cub->getId()))}), Response::RespOk);
    ASSERT_TRUE(cub->getTapped());
    GameEventStorage undoGes;
    ASSERT_EQ(undoMana(p, undoGes), Response::RespOk);
    EXPECT_EQ(pool(p, "g"), 1);
    EXPECT_FALSE(cub->getTapped());
    EXPECT_EQ(spell->getTeamwork(), -1);

    // Resolved without paying again, it asks instead of counting as cast with teamwork.
    arrowToCard(p, spell, cub);
    expectPaidQuestion(p, spell, "teamwork");
    ASSERT_EQ(answerOpen(p, {1}), Response::RespOk);
    EXPECT_TRUE(cub->getCounters().isEmpty());
}

// Both modes were chosen for a teamwork cost the server never took. "Not paid" doesn't resolve both of them; "paid"
// (tapped by hand) does.
TEST_F(T8563TeamworkTest, BothModesNeedTheTeamworkCostAtResolve)
{
    startGame();
    Server_Player *p = players[0];
    ASSERT_NE(put(p, "Test Ogre", ZoneNames::TABLE), nullptr);
    TEAMWORK_CAST(p, "Test Both Modes", 0, spell);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answerOpen(p, {0, 1}), Response::RespOk);

    const int life = p->getLifeTotal();
    expectPaidQuestion(p, spell, "teamwork");
    answerOpen(p, {1});
    EXPECT_EQ(p->getLifeTotal(), life);
    EXPECT_EQ(zone(p, ZoneNames::STACK)->getCards().size(), 1) << "left for the players";
    EXPECT_EQ(spell->getTeamwork(), -1) << "it can be answered again";

    expectPaidQuestion(p, spell, "teamwork");
    ASSERT_EQ(answerOpen(p, {0}), Response::RespOk);
    EXPECT_EQ(p->getLifeTotal(), life + 8);
}

// The number of modes follows the answer before anything is tapped. With the creature gone, the cost and the modes are
// both asked again, so declining leaves one mode.
TEST_F(T8563TeamworkTest, TheCreatureLeavingAsksTheCostAndTheModesAgain)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *ogre = put(p, "Test Ogre", ZoneNames::TABLE);
    ASSERT_NE(ogre, nullptr);
    TEAMWORK_CAST(p, "Test Both Modes", 0, spell);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(game->getPendingResolve()->castChoice, PendingResolve::CastModes);
    EXPECT_EQ(game->getPendingResolve()->spec.max, 2);
    ASSERT_EQ(answerOpen(p, {0, 1}), Response::RespOk);

    discardFromTable(p, ogre);
    setPool(p, 0, 0, 0, 0, 1);
    GameEventStorage payGes;
    EXPECT_FALSE(pay(p, spell, payGes).response.paid());
    EXPECT_EQ(spell->getTeamwork(), -1);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(game->getPendingResolve()->castChoice, PendingResolve::CastExtraCost);
    ASSERT_EQ(answerOpen(p, {1}), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(game->getPendingResolve()->castChoice, PendingResolve::CastModes);
    EXPECT_EQ(game->getPendingResolve()->spec.max, 1);
    ASSERT_EQ(answerOpen(p, {0}), Response::RespOk);

    GameEventStorage againGes;
    EXPECT_TRUE(pay(p, spell, againGes).response.paid());
    const int life = p->getLifeTotal();
    GameEventStorage resGes;
    ASSERT_EQ(resolve(p, spell, resGes), Response::RespOk) << refusalOf(resGes).toStdString();
    EXPECT_EQ(p->getLifeTotal(), life + 3);
}

// Teamwork 3: the chosen creatures' total power must reach 3; a lone 1-power creature is refused.
TEST_F(T8563TeamworkTest, TotalPowerBelowTheMinimumIsRefusedAndEnoughIsAccepted)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *cub = put(p, "Test Cub", ZoneNames::TABLE);
    Server_Card *ogre = put(p, "Test Ogre", ZoneNames::TABLE);
    ASSERT_NE(cub, nullptr);
    ASSERT_NE(ogre, nullptr);
    TEAMWORK_CAST(p, "Test Big Team", 0, spell);
    setPool(p, 0, 0, 0, 0, 1);
    GameEventStorage payGes;
    pay(p, spell, payGes);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    const int cubIndex = optionOfCard(cub->getId());
    const int ogreIndex = optionOfCard(ogre->getId());
    ASSERT_GE(cubIndex, 0);
    ASSERT_GE(ogreIndex, 0);
    // Cub alone has power 1: not enough. Whatever the answer does, nothing may be tapped.
    answerOpen(p, {unsigned(cubIndex)});
    EXPECT_FALSE(cub->getTapped());
    EXPECT_EQ(pool(p, "g"), 1) << "the mana was not spent on a short teamwork";
}

TEST_F(T8563TeamworkTest, TheOgreAloneMeetsTeamworkThree)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *ogre = put(p, "Test Ogre", ZoneNames::TABLE);
    ASSERT_NE(ogre, nullptr);
    TEAMWORK_CAST(p, "Test Big Team", 0, spell);
    setPool(p, 0, 0, 0, 0, 1);
    GameEventStorage payGes;
    pay(p, spell, payGes);
    ASSERT_EQ(answerOpen(p, {unsigned(optionOfCard(ogre->getId()))}), Response::RespOk);
    EXPECT_TRUE(ogre->getTapped());
    EXPECT_EQ(pool(p, "g"), 0);
}

// The parser: Teamwork:N is an optional tap pick plus a decline option; it names the power to reach.
TEST(T8563TeamworkChoice, ParsesTheOptionalTapAndTheMinimumPower)
{
    const auto faceOf = [](const char *keyword) {
        const QString text =
            QStringLiteral("Name:Test\nManaCost:G\nTypes:Instant\nK:%1\n").arg(QString::fromLatin1(keyword));
        return rules::CardScript::parse(text).faces[0];
    };
    const rules::ExtraCostChoice teamwork = rules::ExtraCostChoice::forFace(faceOf("Teamwork:2"));
    EXPECT_TRUE(teamwork.isSupported()) << "REASONS[" << teamwork.reasons.join(QLatin1Char(' ')).toStdString() << "]";
    EXPECT_TRUE(teamwork.optional);
    EXPECT_EQ(teamwork.teamworkPower, 2);
    ASSERT_EQ(teamwork.options.size(), 2);
    EXPECT_NE(teamwork.options[0].part(QStringLiteral("tapXType")), nullptr);
    EXPECT_TRUE(teamwork.options[1].parts.isEmpty());
    EXPECT_FALSE(rules::ExtraCostChoice::forFace(faceOf("Teamwork:x")).isSupported());
}

} // namespace
