/** @file alt_cost_discard_tap_test.cpp
 *  @brief ALT-COST-PICK: an alternative cost that discards cards of a type or taps untapped permanents of a type is
 *         asked for, paid and undone as one with the mana paid beside it.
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
#include "game/server_rules_capabilities.h"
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
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_card_support.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>


namespace
{

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).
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

const char *kScripts[][2] = {
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"swamp", "Name:Swamp\nTypes:Basic Land Swamp\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"ox", "Name:Test Ox\nManaCost:1 G\nTypes:Creature Ox\nPT:2/2\n"},
    {"elf", "Name:Test Elf\nManaCost:G\nTypes:Creature Elf\nPT:1/1\nA:AB$ Mana | Cost$ T | Produced$ G\n"},
    {"rock", "Name:Test Rock\nManaCost:1\nTypes:Artifact\n"},
    {"cache", "Name:Test Cache\nManaCost:2\nTypes:Artifact\n"
              "A:AB$ Mana | Cost$ T | Produced$ G | RestrictValid$ Spell.Creature\n"},
    {"pit", "Name:Test Pit\nManaCost:2\nTypes:Artifact\nA:AB$ Draw | Cost$ Discard<1/Swamp> | NumCards$ 1\n"},
    {"voidstone",
     "Name:Test Voidstone\nManaCost:2\nTypes:Enchantment\n"
     "R:Event$ Moved | ActiveZones$ Battlefield | ValidCard$ Card | Destination$ Graveyard | "
     "ReplaceWith$ Exiled\nSVar:Exiled:DB$ ChangeZone | Origin$ All | Destination$ Exile | Defined$ ReplacedCard\n"},
    {"limbo", "Name:Test Limbo\nManaCost:3 W\nTypes:Enchantment\n"
              "R:Event$ Moved | ActiveZones$ Battlefield | ValidCard$ Card | Destination$ Graveyard | "
              "ReplaceWith$ Elsewhere\n"},
    {"disc", "Name:Test Discard\nManaCost:5 U\nTypes:Instant\n"
             "S:Mode$ AlternativeCost | ValidSA$ Spell.Self | EffectZone$ All | Cost$ Discard<1/Swamp/Swamp card> | "
             "Description$ x\nA:SP$ Draw | NumCards$ 1\n"},
    {"discinst", "Name:Test Discard Instant\nManaCost:5 U\nTypes:Instant\n"
                 "S:Mode$ AlternativeCost | ValidSA$ Spell.Self | EffectZone$ All | Cost$ Discard<1/Instant> | "
                 "Description$ x\nA:SP$ Draw | NumCards$ 1\n"},
    {"disctwo", "Name:Test Discard Two\nManaCost:5 U\nTypes:Instant\n"
                "S:Mode$ AlternativeCost | ValidSA$ Spell.Self | EffectZone$ All | Cost$ G Discard<2/Swamp> | "
                "Description$ x\nA:SP$ Draw | NumCards$ 1\n"},
    {"tapone", "Name:Test Tap\nManaCost:5 U\nTypes:Instant\n"
               "S:Mode$ AlternativeCost | ValidSA$ Spell.Self | EffectZone$ All | Cost$ G "
               "tapXType<1/Creature/creature> | Description$ x\nA:SP$ Draw | NumCards$ 1\n"},
    {"taptwo", "Name:Test Tap Two\nManaCost:5 U\nTypes:Instant\n"
               "S:Mode$ AlternativeCost | ValidSA$ Spell.Self | EffectZone$ All | Cost$ tapXType<2/Creature> | "
               "Description$ x\nA:SP$ Draw | NumCards$ 1\n"},
    {"tapkinds", "Name:Test Tap Kinds\nManaCost:5 U\nTypes:Instant\n"
                 "S:Mode$ AlternativeCost | ValidSA$ Spell.Self | EffectZone$ All | Cost$ "
                 "tapXType<1/Artifact;Creature/artifact or creature> | Description$ x\nA:SP$ Draw | NumCards$ 1\n"},
    {"mayhem", "Name:Test Mayhem\nManaCost:5 R\nTypes:Instant\nK:Mayhem:R\nA:SP$ Draw | NumCards$ 1\n"},
    // #2289: discard a card that shares a colour with the spell (a bare SharesColorWith names the spell itself).
    {"dischue",
     "Name:Test Discard Hue\nManaCost:5 U\nTypes:Instant\n"
     "S:Mode$ AlternativeCost | ValidSA$ Spell.Self | EffectZone$ All | Cost$ "
     "Discard<1/Card.SharesColorWith/card that shares a color> | Description$ x\nA:SP$ Draw | NumCards$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Ox", "Test Elf", "Test Rock", "Test Cache", "Test Pit",
                             "Test Voidstone", "Test Limbo", "Test Discard", "Test Discard Instant", "Test Discard Two",
                             "Test Tap", "Test Tap Two", "Test Tap Kinds", "Test Mayhem", "Test Discard Hue"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Swamp", "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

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

struct Pay
{
    bool preview = false;
    int kicks = -1; ///< times kicked; negative sends none
    bool alt = false;
    bool buyback = false;
    bool hasPayment = false;
    bool signal = false; ///< understands_restriction_refusal
    bool force = false;
    int w = 0, u = 0, b = 0, r = 0, g = 0, c = 0;
    QList<int> sources;          ///< card ids to tap (ability 0)
    QList<QString> sourceChoice; ///< one choice per source, empty for none
};

class AltCostDiscardTapTest : public ::testing::Test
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

    void startGame(bool commander = false, bool automate = true)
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
                          .commanderRules = commander,
                          .automateCardEffects = automate};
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
        game->setActivePhase(3); // FLASH-TIMING: first main phase, so sorcery-speed casts are allowed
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

    static void move(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        CardToMove cardToMove;
        cardToMove.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, zone(player, from), {&cardToMove}, zone(player, to), 0, 0), Response::RespOk);
    }

    static Server_Counter *counter(Server_Player *player, const QString &name)
    {
        for (Server_Counter *c : player->getCounters()) {
            if (c->getName() == name) {
                return c;
            }
        }
        return nullptr;
    }

    static int pool(Server_Player *player, const QString &name)
    {
        const Server_Counter *c = counter(player, name);
        return c ? c->getCount() : -1;
    }

    static void setPool(Server_Player *player, const QString &name, int value)
    {
        Server_Counter *c = counter(player, name);
        ASSERT_NE(c, nullptr);
        ASSERT_TRUE(c->setCount(value) || c->getCount() == value);
    }

    static Paid pay(Server_Player *player, const Server_Card *spell, GameEventStorage &ges, const Pay &p = {})
    {
        Command_PayCost cmd;
        cmd.set_card_id(spell ? spell->getId() : 12345);
        cmd.set_preview(p.preview);
        if (p.kicks >= 0) {
            cmd.set_kicks(p.kicks);
        }
        if (p.buyback) {
            cmd.set_buyback(true);
        }
        if (p.alt) {
            cmd.set_alt_cost(true);
        }
        if (p.signal) {
            cmd.set_understands_restriction_refusal(true);
        }
        if (p.force) {
            cmd.set_force(true);
        }
        if (p.hasPayment) {
            auto *m = cmd.mutable_payment();
            m->set_w(p.w);
            m->set_u(p.u);
            m->set_b(p.b);
            m->set_r(p.r);
            m->set_g(p.g);
            m->set_c(p.c);
        }
        for (int i = 0; i < p.sources.size(); ++i) {
            auto *source = cmd.add_sources();
            source->set_card_id(p.sources[i]);
            if (!p.sourceChoice.value(i).isEmpty()) {
                source->add_choice(p.sourceChoice[i].toStdString());
            }
        }
        ResponseContainer rc(0);
        Paid result;
        result.code = player->cmdPayCost(cmd, rc, ges);
        if (auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension())) {
            result.response = *re;
            result.hasResponse = true;
        }
        return result;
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

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    /// Moves every card called @p name out of the hand of @p player into the library.
    static void emptyHandOf(Server_Player *player, const QString &name)
    {
        for (Server_Card *card : zone(player, ZoneNames::HAND)->getCards()) {
            if (card->getName() == name) {
                move(player, card, ZoneNames::HAND, ZoneNames::DECK);
            }
        }
    }

    /// Answers the open prompt with option @p index, or cancels it when negative.
    void answer(Server_Player *player, int index)
    {
        const PendingResolve *prompt = game->getPendingResolve();
        ASSERT_NE(prompt, nullptr);
        Command_PromptResponse cmd;
        cmd.set_prompt_id(prompt->promptId);
        if (index < 0) {
            cmd.set_cancel(true);
        } else {
            cmd.add_option(index);
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->cmdPromptResponse(cmd, rc, ges), Response::RespOk);
    }

    /// Answers the open prompt with several options.
    void answerAll(Server_Player *player, const QList<int> &indexes)
    {
        const PendingResolve *prompt = game->getPendingResolve();
        ASSERT_NE(prompt, nullptr);
        Command_PromptResponse cmd;
        cmd.set_prompt_id(prompt->promptId);
        for (const int index : indexes) {
            cmd.add_option(index);
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->cmdPromptResponse(cmd, rc, ges), Response::RespOk);
    }

    /// Pays with picks sent directly, as a payment re-run after a prompt does.
    CostPayResult
    payWith(Server_Player *player, Server_Card *spell, const QList<int> &picks, const QList<int> &taps = {})
    {
        CostPayRequest request;
        request.altCost = true;
        request.hasAltPicks = true;
        request.altPicks = picks;
        for (const int id : taps) {
            CostPayRequest::Tap tap;
            tap.cardId = id;
            tap.abilityIndex = 0;
            request.taps.append(tap);
        }
        GameEventStorage ges;
        return CostPayer(game, player, &server.library).pay(spell, request, {}, &ges);
    }

    int discardsThisTurn(Server_Player *player) const
    {
        return game->getTurnHistory()->discarded.value(player->getPlayerId());
    }

    /// Casts Test Discard Instant from hand, discards @p name for its alternative cost and answers the prompt;
    /// returns the discarded card in the graveyard (the discard is noted like any other).
    Server_Card *discardForAltCost(Server_Player *player, const QString &name)
    {
        Server_Card *card = put(player, name, ZoneNames::HAND);
        if (!card) {
            return nullptr;
        }
        const int id = card->getId();
        Server_Card *spell = put(player, "Test Discard Instant", ZoneNames::STACK);
        if (!spell) {
            return nullptr;
        }
        GameEventStorage ges;
        EXPECT_FALSE(pay(player, spell, ges, Pay{.alt = true}).response.paid());
        const PendingResolve *prompt = game->getPendingResolve();
        if (!prompt) {
            return nullptr;
        }
        int index = -1;
        for (int i = 0; i < prompt->spec.options.size(); ++i) {
            if (prompt->spec.options[i].cardId == id) {
                index = i;
            }
        }
        EXPECT_GE(index, 0);
        answer(player, index);
        return zone(player, ZoneNames::GRAVE)->getCard(id);
    }

    static int handSize(Server_Player *player)
    {
        return zone(player, ZoneNames::HAND)->getCards().size();
    }
};

/// Casts @p name onto the stack and returns the spell.
#define CAST(spell, name, p)                                                                                           \
    Server_Card *spell = put(p, name, ZoneNames::STACK);                                                               \
    ASSERT_NE(spell, nullptr)

TEST_F(AltCostDiscardTapTest, DiscardAsksForACardOfTheTypeAndUndoReturnsIt)
{
    startGame();
    Server_Player *p = players[0];
    emptyHandOf(p, "Swamp");
    Server_Card *swamp = put(p, "Swamp", ZoneNames::HAND);
    ASSERT_NE(swamp, nullptr);
    const int id = swamp->getId();
    CAST(spell, "Test Discard", p);
    const int hand = handSize(p);
    const int discards = discardsThisTurn(p);
    GameEventStorage ges;
    EXPECT_FALSE(pay(p, spell, ges, Pay{.alt = true}).response.paid());
    const PendingResolve *prompt = game->getPendingResolve();
    ASSERT_NE(prompt, nullptr);
    EXPECT_EQ(prompt->spec.kind, PromptSpec::PickCards);
    EXPECT_TRUE(prompt->spec.text.contains("discard")) << prompt->spec.text.toStdString();
    ASSERT_EQ(prompt->spec.options.size(), 1) << "only a Swamp card may pay";
    EXPECT_EQ(prompt->spec.options.first().cardId, id);
    EXPECT_EQ(prompt->spec.options.first().zoneName, ZoneNames::HAND);
    EXPECT_EQ(handSize(p), hand) << "nothing moves before the answer";
    answer(p, 0);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(handSize(p), hand - 1);
    EXPECT_NE(zone(p, ZoneNames::GRAVE)->getCard(id), nullptr);
    EXPECT_EQ(discardsThisTurn(p), discards + 1);
    EXPECT_EQ(undoMana(p, ges), Response::RespOk);
    EXPECT_EQ(handSize(p), hand);
    EXPECT_NE(zone(p, ZoneNames::HAND)->getCard(id), nullptr);
    EXPECT_EQ(discardsThisTurn(p), discards);
    EXPECT_NE(zone(p, ZoneNames::STACK)->getCard(spell->getId()), nullptr);
}

// #2289: `Discard<1/Card.SharesColorWith>` offers the cards that share a colour with the spell being cast, and only
// those: the spell is the filter's source.
TEST_F(AltCostDiscardTapTest, ADiscardThatSharesAColorWithTheSpellIsOffered)
{
    startGame();
    Server_Player *p = players[0];
    for (const char *name : {"Test Discard", "Test Discard Instant", "Test Discard Two", "Test Tap", "Test Tap Two",
                             "Test Bear", "Test Discard Hue"}) {
        emptyHandOf(p, name);
    }
    Server_Card *blue = put(p, "Test Discard Instant", ZoneNames::HAND);
    ASSERT_NE(blue, nullptr);
    ASSERT_NE(put(p, "Test Bear", ZoneNames::HAND), nullptr); // green: shares no colour with a blue spell
    const int id = blue->getId();
    CAST(spell, "Test Discard Hue", p);
    GameEventStorage ges;
    EXPECT_FALSE(pay(p, spell, ges, Pay{.alt = true}).response.paid());
    const PendingResolve *prompt = game->getPendingResolve();
    ASSERT_NE(prompt, nullptr) << "a card sharing a colour can pay, so the player is asked";
    EXPECT_EQ(prompt->spec.kind, PromptSpec::PickCards);
    ASSERT_EQ(prompt->spec.options.size(), 1) << "only the blue card shares a colour with the blue spell";
    EXPECT_EQ(prompt->spec.options.first().cardId, id);
    answer(p, 0);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_NE(zone(p, ZoneNames::GRAVE)->getCard(id), nullptr);
    EXPECT_EQ(undoMana(p, ges), Response::RespOk);
    EXPECT_NE(zone(p, ZoneNames::HAND)->getCard(id), nullptr);
}

TEST_F(AltCostDiscardTapTest, TheSpellItselfCannotBeDiscardedForIt)
{
    startGame();
    Server_Player *p = players[0];
    for (const char *name : {"Test Discard", "Test Discard Two", "Test Tap", "Test Tap Two"}) {
        emptyHandOf(p, name);
    }
    // Priced from the hand, where the spell is itself a matching card.
    emptyHandOf(p, "Test Discard Instant");
    Server_Card *spell = put(p, "Test Discard Instant", ZoneNames::HAND);
    ASSERT_NE(spell, nullptr);
    const CostPayResult result = payWith(p, spell, {spell->getId()});
    EXPECT_EQ(result.outcome, CostPayResult::Refused);
    EXPECT_NE(zone(p, ZoneNames::HAND)->getCard(spell->getId()), nullptr);
}

TEST_F(AltCostDiscardTapTest, DiscardOfTheWrongTypeOrTooFewIsRefusedAndChangesNothing)
{
    startGame();
    Server_Player *p = players[0];
    emptyHandOf(p, "Swamp");
    Server_Card *forest = put(p, "Forest", ZoneNames::HAND);
    Server_Card *swamp = put(p, "Swamp", ZoneNames::HAND);
    ASSERT_TRUE(forest && swamp);
    CAST(one, "Test Discard", p);
    CAST(two, "Test Discard Two", p);
    setPool(p, "g", 1);
    const int hand = handSize(p);
    const int grave = zone(p, ZoneNames::GRAVE)->getCards().size();
    EXPECT_EQ(payWith(p, one, {forest->getId()}).outcome, CostPayResult::Refused) << "a Forest is no Swamp";
    EXPECT_EQ(payWith(p, one, {}).outcome, CostPayResult::Refused) << "one card is needed";
    EXPECT_EQ(payWith(p, two, {swamp->getId(), swamp->getId()}).outcome, CostPayResult::Refused);
    GameEventStorage ges;
    EXPECT_EQ(pay(p, two, ges, Pay{.alt = true}).code, Response::RespContextError) << "only one Swamp in hand";
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(handSize(p), hand);
    EXPECT_EQ(zone(p, ZoneNames::GRAVE)->getCards().size(), grave);
    EXPECT_EQ(pool(p, "g"), 1);
    EXPECT_EQ(undoMana(p, ges), Response::RespContextError) << "nothing was paid";
}

TEST_F(AltCostDiscardTapTest, TwoDiscardsAndManaArePaidAndUndoneTogether)
{
    startGame();
    Server_Player *p = players[0];
    emptyHandOf(p, "Swamp");
    Server_Card *first = put(p, "Swamp", ZoneNames::HAND);
    Server_Card *second = put(p, "Swamp", ZoneNames::HAND);
    ASSERT_TRUE(first && second);
    CAST(spell, "Test Discard Two", p);
    GameEventStorage ges;
    pay(p, spell, ges, Pay{.alt = true});
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "the mana isn't there yet, so nothing is asked";
    setPool(p, "g", 1);
    QList<int> order;
    for (const Server_Card *card : zone(p, ZoneNames::HAND)->getCards()) {
        order << card->getId();
    }
    pay(p, spell, ges, Pay{.alt = true});
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answerAll(p, {0, 1});
    EXPECT_EQ(pool(p, "g"), 0);
    EXPECT_NE(zone(p, ZoneNames::GRAVE)->getCard(first->getId()), nullptr);
    EXPECT_NE(zone(p, ZoneNames::GRAVE)->getCard(second->getId()), nullptr);
    EXPECT_EQ(undoMana(p, ges), Response::RespOk);
    EXPECT_EQ(pool(p, "g"), 1);
    QList<int> back;
    for (const Server_Card *card : zone(p, ZoneNames::HAND)->getCards()) {
        back << card->getId();
    }
    EXPECT_EQ(back, order) << "each card is back in its place";
}

TEST_F(AltCostDiscardTapTest, TapPaysWithASummoningSickCreatureAndUndoUntapsOnlyIt)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *bear = put(p, "Test Bear");
    Server_Card *ox = put(p, "Test Ox");
    Server_Card *rock = put(p, "Test Rock");
    ASSERT_TRUE(bear && ox && rock);
    bear->setSummoningSick(true);
    ox->setTapped(true); // tapped before: can't pay, and undo leaves it tapped
    CAST(spell, "Test Tap", p);
    setPool(p, "g", 1);
    GameEventStorage ges;
    EXPECT_FALSE(pay(p, spell, ges, Pay{.alt = true}).response.paid());
    const PendingResolve *prompt = game->getPendingResolve();
    ASSERT_NE(prompt, nullptr);
    EXPECT_TRUE(prompt->spec.text.contains("tap")) << prompt->spec.text.toStdString();
    ASSERT_EQ(prompt->spec.options.size(), 1) << "an untapped creature only";
    EXPECT_EQ(prompt->spec.options.first().cardId, bear->getId());
    EXPECT_EQ(prompt->spec.options.first().zoneName, ZoneNames::TABLE);
    EXPECT_FALSE(bear->getTapped());
    answer(p, 0);
    EXPECT_TRUE(bear->getTapped());
    EXPECT_FALSE(rock->getTapped());
    EXPECT_EQ(pool(p, "g"), 0);
    EXPECT_EQ(undoMana(p, ges), Response::RespOk);
    EXPECT_FALSE(bear->getTapped());
    EXPECT_TRUE(ox->getTapped());
    EXPECT_EQ(pool(p, "g"), 1);
}

TEST_F(AltCostDiscardTapTest, TapOfEitherTypeOffersBothAndNothingElse)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *bear = put(p, "Test Bear");
    Server_Card *rock = put(p, "Test Rock");
    Server_Card *land = put(p, "Forest");
    ASSERT_TRUE(bear && rock && land);
    CAST(spell, "Test Tap Kinds", p);
    GameEventStorage ges;
    EXPECT_FALSE(pay(p, spell, ges, Pay{.alt = true}).response.paid());
    const PendingResolve *prompt = game->getPendingResolve();
    ASSERT_NE(prompt, nullptr);
    ASSERT_EQ(prompt->spec.options.size(), 2);
    int rockAt = -1;
    for (int i = 0; i < 2; ++i) {
        const int id = prompt->spec.options[i].cardId;
        EXPECT_TRUE(id == bear->getId() || id == rock->getId());
        rockAt = id == rock->getId() ? i : rockAt;
    }
    ASSERT_GE(rockAt, 0);
    answer(p, rockAt);
    EXPECT_TRUE(rock->getTapped());
    EXPECT_FALSE(bear->getTapped());
    EXPECT_EQ(undoMana(p, ges), Response::RespOk);
    EXPECT_FALSE(rock->getTapped());
}

TEST_F(AltCostDiscardTapTest, TapOfTheWrongTypeOrTooFewIsRefusedAndChangesNothing)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *bear = put(p, "Test Bear");
    Server_Card *rock = put(p, "Test Rock");
    Server_Card *theirs = put(players[1], "Test Ox");
    ASSERT_TRUE(bear && rock && theirs);
    CAST(one, "Test Tap", p);
    CAST(two, "Test Tap Two", p);
    setPool(p, "g", 1);
    EXPECT_EQ(payWith(p, one, {rock->getId()}).outcome, CostPayResult::Refused) << "an artifact is no creature";
    GameEventStorage ges;
    EXPECT_EQ(pay(p, two, ges, Pay{.alt = true}).code, Response::RespContextError) << "only one creature";
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_FALSE(bear->getTapped());
    EXPECT_FALSE(rock->getTapped());
    EXPECT_FALSE(theirs->getTapped());
    EXPECT_EQ(pool(p, "g"), 1);
    EXPECT_EQ(undoMana(p, ges), Response::RespContextError) << "nothing was paid";
}

TEST_F(AltCostDiscardTapTest, ACreatureTappedForManaCannotAlsoPayTheTap)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *elf = put(p, "Test Elf");
    ASSERT_NE(elf, nullptr);
    elf->setSummoningSick(false);
    CAST(spell, "Test Tap", p);
    GameEventStorage ges;
    // The only creature is needed for the cost, so it isn't offered as a mana source.
    const Paid preview = pay(p, spell, ges, Pay{.preview = true, .alt = true});
    for (const auto &source : preview.response.sources()) {
        EXPECT_NE(source.card_id(), elf->getId());
    }
    EXPECT_EQ(pay(p, spell, ges, Pay{.alt = true, .sources = {elf->getId()}}).code, Response::RespContextError);
    EXPECT_FALSE(elf->getTapped());
    EXPECT_EQ(pool(p, "g"), 0);

    Server_Card *bear = put(p, "Test Bear");
    ASSERT_NE(bear, nullptr);
    EXPECT_EQ(payWith(p, spell, {elf->getId()}, {elf->getId()}).outcome, CostPayResult::Refused);
    EXPECT_FALSE(elf->getTapped());
    EXPECT_FALSE(bear->getTapped());
    EXPECT_EQ(pool(p, "g"), 0);
    // The elf makes the mana and the bear pays the tap; one undo takes both back.
    pay(p, spell, ges, Pay{.alt = true, .sources = {elf->getId()}});
    const PendingResolve *prompt = game->getPendingResolve();
    ASSERT_NE(prompt, nullptr);
    ASSERT_EQ(prompt->spec.options.size(), 1);
    EXPECT_EQ(prompt->spec.options.first().cardId, bear->getId());
    answer(p, 0);
    EXPECT_TRUE(elf->getTapped());
    EXPECT_TRUE(bear->getTapped());
    EXPECT_EQ(pool(p, "g"), 0);
    EXPECT_EQ(undoMana(p, ges), Response::RespOk);
    EXPECT_FALSE(elf->getTapped());
    EXPECT_FALSE(bear->getTapped());
    EXPECT_EQ(pool(p, "g"), 0);
}

TEST_F(AltCostDiscardTapTest, UndoIsRefusedWholeWhenATappedCreatureWasUntappedSince)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *bear = put(p, "Test Bear");
    Server_Card *ox = put(p, "Test Ox");
    ASSERT_TRUE(bear && ox);
    CAST(spell, "Test Tap Two", p);
    GameEventStorage ges;
    pay(p, spell, ges, Pay{.alt = true});
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answerAll(p, {0, 1});
    ASSERT_TRUE(bear->getTapped() && ox->getTapped());
    ox->setTapped(false);
    EXPECT_EQ(undoMana(p, ges), Response::RespContextError);
    EXPECT_TRUE(bear->getTapped());
}

/// Floats one restricted G (creature spells only) from a Test Cache; returns a ready Test Bear.
#define FLOAT_RESTRICTED(bear)                                                                                         \
    Server_Card *cache = put(p, "Test Cache");                                                                         \
    Server_Card *bear = put(p, "Test Bear");                                                                           \
    ASSERT_TRUE(cache &&bear);                                                                                         \
    bear->setSummoningSick(false);                                                                                     \
    {                                                                                                                  \
        Command_TapForMana tapCmd;                                                                                     \
        tapCmd.set_card_id(cache->getId());                                                                            \
        tapCmd.set_ability_index(0);                                                                                   \
        tapCmd.add_choice("G");                                                                                        \
        ResponseContainer tapRc(0);                                                                                    \
        GameEventStorage tapGes;                                                                                       \
        ASSERT_EQ(p->cmdTapForMana(tapCmd, tapRc, tapGes), Response::RespOk);                                          \
    }                                                                                                                  \
    ASSERT_EQ(pool(p, "g"), 1)

TEST_F(AltCostDiscardTapTest, RestrictedManaIsRefusedBeforeTheDiscardOrTapPromptIsAsked)
{
    startGame();
    Server_Player *p = players[0];
    FLOAT_RESTRICTED(bear);
    CAST(spell, "Test Tap", p); // an instant: the creature-only mana can't pay for it
    GameEventStorage ges;
    const Paid refused = pay(p, spell, ges, Pay{.alt = true, .hasPayment = true, .signal = true, .g = 1});
    EXPECT_EQ(refused.code, Response::RespOk);
    EXPECT_FALSE(refused.response.paid());
    EXPECT_EQ(refused.response.restriction_refusals_size(), 1);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "refused before the player is asked";
    EXPECT_FALSE(bear->getTapped());
    EXPECT_EQ(pool(p, "g"), 1);
    emptyHandOf(p, "Swamp");
    ASSERT_TRUE(put(p, "Swamp", ZoneNames::HAND) && put(p, "Swamp", ZoneNames::HAND));
    CAST(discSpell, "Test Discard Two", p);
    const Paid refusedDiscard = pay(p, discSpell, ges, Pay{.alt = true, .hasPayment = true, .signal = true, .g = 1});
    EXPECT_FALSE(refusedDiscard.response.paid());
    EXPECT_EQ(refusedDiscard.response.restriction_refusals_size(), 1);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(pool(p, "g"), 1);
}

TEST_F(AltCostDiscardTapTest, ForceStillPaysAfterTheDiscardOrTapAnswer)
{
    startGame();
    Server_Player *p = players[0];
    FLOAT_RESTRICTED(bear);
    CAST(spell, "Test Tap", p);
    GameEventStorage ges;
    pay(p, spell, ges, Pay{.alt = true, .hasPayment = true, .signal = true, .force = true, .g = 1});
    const PendingResolve *prompt = game->getPendingResolve();
    ASSERT_NE(prompt, nullptr) << "forced past the refusal, the tap is asked";
    ASSERT_NE(prompt->altCostRequest, nullptr);
    EXPECT_TRUE(prompt->altCostRequest->force);
    answer(p, 0);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(bear->getTapped());
    EXPECT_EQ(pool(p, "g"), 0);
    EXPECT_EQ(undoMana(p, ges), Response::RespOk);
    EXPECT_FALSE(bear->getTapped());
    EXPECT_EQ(pool(p, "g"), 1);
}

TEST_F(AltCostDiscardTapTest, DiscardUnderAnExileInsteadEffectGoesToExileAndStillPays)
{
    startGame();
    Server_Player *p = players[0];
    ASSERT_NE(put(players[1], "Test Voidstone"), nullptr);
    emptyHandOf(p, "Swamp");
    Server_Card *swamp = put(p, "Swamp", ZoneNames::HAND);
    ASSERT_NE(swamp, nullptr);
    const int id = swamp->getId();
    CAST(spell, "Test Discard", p);
    const int hand = handSize(p);
    const int discards = discardsThisTurn(p);
    GameEventStorage ges;
    EXPECT_FALSE(pay(p, spell, ges, Pay{.alt = true}).response.paid());
    ASSERT_NE(game->getPendingResolve(), nullptr) << "exile instead doesn't stop the cost being paid";
    answer(p, 0);
    EXPECT_EQ(handSize(p), hand - 1);
    EXPECT_NE(zone(p, ZoneNames::EXILE)->getCard(id), nullptr);
    EXPECT_EQ(zone(p, ZoneNames::GRAVE)->getCard(id), nullptr);
    EXPECT_EQ(discardsThisTurn(p), discards + 1) << "still discarded";
    EXPECT_EQ(undoMana(p, ges), Response::RespOk);
    EXPECT_NE(zone(p, ZoneNames::HAND)->getCard(id), nullptr);
    EXPECT_EQ(zone(p, ZoneNames::EXILE)->getCard(id), nullptr);
    EXPECT_EQ(discardsThisTurn(p), discards);
}

TEST_F(AltCostDiscardTapTest, UndoOfAnExiledDiscardIsRefusedWhenItLeftExile)
{
    startGame();
    Server_Player *p = players[0];
    ASSERT_NE(put(players[1], "Test Voidstone"), nullptr);
    emptyHandOf(p, "Swamp");
    Server_Card *swamp = put(p, "Swamp", ZoneNames::HAND);
    ASSERT_NE(swamp, nullptr);
    CAST(spell, "Test Discard", p);
    GameEventStorage ges;
    pay(p, spell, ges, Pay{.alt = true});
    answer(p, 0);
    move(p, zone(p, ZoneNames::EXILE)->getCard(swamp->getId()), ZoneNames::EXILE, ZoneNames::GRAVE);
    EXPECT_EQ(undoMana(p, ges), Response::RespContextError);
}

TEST_F(AltCostDiscardTapTest, DiscardUnderAReplacementTheServerCannotReadIsNotOffered)
{
    startGame();
    Server_Player *p = players[0];
    ASSERT_NE(put(players[1], "Test Limbo"), nullptr);
    emptyHandOf(p, "Swamp");
    Server_Card *swamp = put(p, "Swamp", ZoneNames::HAND);
    ASSERT_NE(swamp, nullptr);
    CAST(spell, "Test Discard", p);
    const int hand = handSize(p);
    GameEventStorage ges;
    const Paid paid = pay(p, spell, ges, Pay{.alt = true});
    EXPECT_FALSE(paid.response.paid());
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(handSize(p), hand);
    EXPECT_NE(zone(p, ZoneNames::HAND)->getCard(swamp->getId()), nullptr);
    EXPECT_EQ(undoMana(p, ges), Response::RespContextError) << "nothing was paid";
}

TEST_F(AltCostDiscardTapTest, AbilityCostDiscardFollowsTheSameReplacements)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *pit = put(p, "Test Pit");
    Server_Card *stone = put(players[1], "Test Voidstone");
    ASSERT_TRUE(pit && stone);
    emptyHandOf(p, "Swamp");
    Server_Card *swamp = put(p, "Swamp", ZoneNames::HAND);
    ASSERT_NE(swamp, nullptr);
    Command_ActivateAbility cmd;
    cmd.set_card_id(pit->getId());
    cmd.set_ability_index(0);
    cmd.set_pay_cost(true);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(p->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
    Server_Card *token = nullptr;
    for (Server_Card *c : zone(p, ZoneNames::STACK)->getCards()) {
        token = c;
    }
    ASSERT_NE(token, nullptr);
    GameEventStorage payGes;
    pay(p, token, payGes);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answer(p, 0);
    EXPECT_NE(zone(p, ZoneNames::EXILE)->getCard(swamp->getId()), nullptr);
    EXPECT_EQ(zone(p, ZoneNames::GRAVE)->getCard(swamp->getId()), nullptr);
    EXPECT_EQ(undoMana(p, payGes), Response::RespOk);
    EXPECT_NE(zone(p, ZoneNames::HAND)->getCard(swamp->getId()), nullptr);
}

TEST_F(AltCostDiscardTapTest, MayhemCastsFromTheGraveyardForItsCostAfterADiscard)
{
    startGame();
    Server_Player *p = players[0];
    emptyHandOf(p, "Test Mayhem");
    Server_Card *mayhem = discardForAltCost(p, "Test Mayhem");
    ASSERT_NE(mayhem, nullptr);
    EXPECT_TRUE(game->getTurnHistory()->wasDiscarded(mayhem->getSerial()));
    move(p, mayhem, ZoneNames::GRAVE, ZoneNames::STACK);
    setPool(p, "r", 1);
    GameEventStorage ges;
    const Paid paid = pay(p, mayhem, ges, Pay{.alt = true});
    EXPECT_TRUE(paid.response.paid()) << "one red mana, not the six of the mana cost";
    EXPECT_TRUE(paid.response.alt_cost_paid());
    EXPECT_EQ(pool(p, "r"), 0);
    EXPECT_EQ(undoMana(p, ges), Response::RespOk);
    EXPECT_EQ(pool(p, "r"), 1);
    EXPECT_NE(zone(p, ZoneNames::STACK)->getCard(mayhem->getId()), nullptr) << "the spell stays on the stack";
}

TEST_F(AltCostDiscardTapTest, AMayhemSpellGoesToTheGraveyardWhenItResolves)
{
    startGame();
    Server_Player *p = players[0];
    emptyHandOf(p, "Test Mayhem");
    Server_Card *mayhem = discardForAltCost(p, "Test Mayhem");
    ASSERT_NE(mayhem, nullptr);
    move(p, mayhem, ZoneNames::GRAVE, ZoneNames::STACK);
    setPool(p, "r", 1);
    GameEventStorage payGes;
    ASSERT_TRUE(pay(p, mayhem, payGes, Pay{.alt = true}).response.paid());
    GameEventStorage resolveGes;
    ASSERT_EQ(resolve(p, mayhem, resolveGes), Response::RespOk);
    EXPECT_EQ(mayhem->getZone()->getName(), QString(ZoneNames::GRAVE)) << "no exile rider";
    EXPECT_EQ(zone(p, ZoneNames::EXILE)->getCard(mayhem->getId()), nullptr);
}

TEST_F(AltCostDiscardTapTest, MayhemIsRefusedWithoutADiscardThisTurn)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *mayhem = put(p, "Test Mayhem", ZoneNames::HAND);
    ASSERT_NE(mayhem, nullptr);
    move(p, mayhem, ZoneNames::HAND, ZoneNames::GRAVE); // a plain move is no discard
    move(p, mayhem, ZoneNames::GRAVE, ZoneNames::STACK);
    setPool(p, "r", 1);
    GameEventStorage ges;
    const Paid paid = pay(p, mayhem, ges, Pay{.alt = true});
    EXPECT_FALSE(paid.response.paid());
    EXPECT_TRUE(paid.hasIssueContaining("mayhem")) << "the refusal says why";
    EXPECT_EQ(pool(p, "r"), 1);
    EXPECT_EQ(undoMana(p, ges), Response::RespContextError) << "nothing was paid";
}

TEST_F(AltCostDiscardTapTest, MayhemIsRefusedFromTheHand)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *mayhem = put(p, "Test Mayhem", ZoneNames::HAND);
    ASSERT_NE(mayhem, nullptr);
    move(p, mayhem, ZoneNames::HAND, ZoneNames::STACK);
    setPool(p, "r", 1);
    GameEventStorage ges;
    const Paid paid = pay(p, mayhem, ges, Pay{.alt = true});
    EXPECT_FALSE(paid.response.paid()) << "Mayhem casts from a graveyard only";
    EXPECT_TRUE(paid.hasIssueContaining("not from this zone"));
}

TEST_F(AltCostDiscardTapTest, UndoingADiscardForgetsTheMayhemPermission)
{
    startGame();
    Server_Player *p = players[0];
    emptyHandOf(p, "Test Mayhem");
    Server_Card *mayhem = discardForAltCost(p, "Test Mayhem");
    ASSERT_NE(mayhem, nullptr);
    ASSERT_TRUE(game->getTurnHistory()->wasDiscarded(mayhem->getSerial()));
    GameEventStorage undoGes;
    EXPECT_EQ(undoMana(p, undoGes), Response::RespOk);
    EXPECT_TRUE(zone(p, ZoneNames::HAND)->getCards().contains(mayhem));
    EXPECT_FALSE(game->getTurnHistory()->wasDiscarded(mayhem->getSerial()));
}

} // namespace
