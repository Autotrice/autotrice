/** @file train_t8_576_impending_test.cpp
 *  @brief Impending (CR 702.176): cast from hand for the impending cost, the permanent enters with its time counters,
 *         is not a creature while it has one, and loses one at the beginning of its controller's end step.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
#include "game/server_rules_capabilities.h"
#include "game/server_rules_support.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_create_token.pb.h>
#include <libcockatrice/protocol/pb/event_destroy_card.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_move_card.pb.h>
#include <libcockatrice/protocol/pb/event_reveal_cards.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_card_support.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/alt_cast_spec.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/etb_counter.h>
#include <libcockatrice/rules/spell_ability_selector.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng;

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
    void sendProtocolItem(const GameEventContainer &item) override
    {
        for (const GameEvent &event : item.event_list()) {
            seen.append(event);
        }
    }
    QList<GameEvent> seen; ///< every game event this client was sent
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
    {"plains", "Name:Plains\nTypes:Basic Land Plains\n"},
    {"overlord",
     "Name:Test Overlord\nManaCost:5 W W\nTypes:Enchantment Creature Avatar\nPT:6/6\nK:Impending:4:2 W W\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Overlord", "Test Overlord", "Test Overlord"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Plains", "main");
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

constexpr int kEndStep = 10;

class ImpendingTest : public ::testing::Test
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
        if (qstrcmp(to, ZoneNames::STACK) == 0) {
            // A spell is cast from the hand (dash is for a hand cast only): draw it there first if it is in the
            // library.
            bool inHand = false;
            for (const Server_Card *card : zone(player, ZoneNames::HAND)->getCards()) {
                inHand = inHand || card->getName() == name;
            }
            if (!inHand) {
                put(player, name, ZoneNames::HAND);
            }
        }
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

    Response::ResponseCode send(Server_Player *player, const GameCommand &command, GameEventStorage &ges)
    {
        ResponseContainer rc(0);
        return player->processGameCommand(command, rc, ges);
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        const Response::ResponseCode code = send(player, command, ges);
        ges.sendToGame(game);
        return code;
    }

    /// Pays for @p spell from a pool of @p red red, @p black black and @p green generic-capable green mana; @p alt
    /// picks the alternative cost.
    Response_PayCost pay(Server_Player *player, const Server_Card *spell, bool alt, int red, int black = 0)
    {
        setPool(player, "w", red);
        setPool(player, "b", black);
        setPool(player, "r", 0);
        setPool(player, "g", 0);
        Command_PayCost cmd;
        cmd.set_card_id(spell->getId());
        cmd.set_alt_cost(alt);
        ResponseContainer rc(0);
        GameEventStorage ges;
        player->cmdPayCost(cmd, rc, ges);
        auto *response = dynamic_cast<Response_PayCost *>(rc.getResponseExtension());
        return response ? *response : Response_PayCost();
    }

    /// Moves @p card from the stack to its controller's battlefield; returns what is left to be done by hand.
    QStringList enter(Server_Player *player, const Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        GameEventStorage ges;
        EXPECT_EQ(send(player, command, ges), Response::RespOk);
        QStringList reasons;
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                reasons << QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return reasons;
    }

    void resolveCard(Server_Player *player, const Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        EXPECT_EQ(send(player, command), Response::RespOk);
    }

    static QList<Server_Card *> offers(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                result.append(card);
            }
        }
        return result;
    }

    void resolveOnlyOffer(Server_Player *player)
    {
        const QList<Server_Card *> all = offers(player);
        ASSERT_EQ(all.size(), 1);
        resolveCard(player, all.first());
    }

    /// Casts "Test Dasher" (dash {1}{R}, mana cost {2}{R}) for @p dash or its mana cost and moves it to the
    /// battlefield.
    Server_Card *castDasher(Server_Player *player, bool dash)
    {
        Server_Card *card = put(player, "Test Dasher", ZoneNames::STACK);
        if (!card) {
            return nullptr;
        }
        EXPECT_TRUE(pay(player, card, dash, dash ? 2 : 3).paid());
        EXPECT_TRUE(enter(player, card).isEmpty());
        return card;
    }

    /// @p player resolves @p spell aimed at @p target.
    void castAt(Server_Player *player, const QString &spell, const Server_Card *target)
    {
        Server_Card *card = put(player, spell, ZoneNames::STACK);
        ASSERT_NE(card, nullptr);
        GameCommand command;
        auto *arrow = command.MutableExtension(Command_CreateArrow::ext);
        arrow->set_start_player_id(player->getPlayerId());
        arrow->set_start_zone(ZoneNames::STACK);
        arrow->set_start_card_id(card->getId());
        arrow->set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        arrow->set_target_zone(target->getZone()->getName().toStdString());
        arrow->set_target_card_id(target->getId());
        ASSERT_EQ(send(player, command), Response::RespOk);
        resolveCard(player, card);
    }

    static bool in(Server_Player *player, const char *name, const Server_Card *card)
    {
        return zone(player, name)->getCards().contains(const_cast<Server_Card *>(card));
    }

    static int handSize(Server_Player *player)
    {
        return zone(player, ZoneNames::HAND)->getCards().size();
    }
    /// Passes the turn around until it is @p player's again, in its first main phase.
    void newTurnOf(Server_Player *player)
    {
        for (int i = 0; i < 2; ++i) {
            GameCommand command;
            command.MutableExtension(Command_NextTurn::ext);
            ASSERT_EQ(send(players[game->getActivePlayer()], command), Response::RespOk);
        }
        ASSERT_EQ(game->getActivePlayer(), player->getPlayerId());
        game->setActivePhase(3);
    }

    static int timeCounters(const Server_Card *card)
    {
        const int id = card->counterIdForType(QStringLiteral("TIME"));
        return id >= 0 ? card->getCounter(id) : 0;
    }

    QStringList typesOf(const Server_Card *card)
    {
        return serverrules::factsOf(server.library, card, true).types;
    }

    /// Casts "Test Overlord" for its impending cost (or its mana cost) and moves it to the battlefield.
    Server_Card *castOverlord(Server_Player *player, bool impending)
    {
        Server_Card *card = put(player, "Test Overlord", ZoneNames::STACK);
        if (!card) {
            return nullptr;
        }
        EXPECT_TRUE(pay(player, card, impending, impending ? 4 : 7).paid());
        EXPECT_TRUE(enter(player, card).isEmpty());
        return card;
    }
};

TEST_F(ImpendingTest, ParsesIntoCostCountersTypeLossAndTick)
{
    const rules::CardScript script = rules::CardScript::parse(QString::fromUtf8(kScripts[2][1]));
    ASSERT_EQ(script.faces.size(), 1);
    const rules::CardFace &face = script.faces.first();
    EXPECT_TRUE(face.keywords.contains(QStringLiteral("etbCounter:TIME:4:ValidCard$ Card.Self+impended")));
    const rules::EtbCounter etb =
        rules::EtbCounter::parse(QStringLiteral("etbCounter:TIME:4:ValidCard$ Card.Self+impended"));
    EXPECT_TRUE(etb.isValid());
    EXPECT_EQ(etb.selfProps, QStringList{QStringLiteral("impended")});
    const QList<rules::AlternativeCostStatic> alts = rules::AlternativeCostStatic::forSpell(face);
    ASSERT_EQ(alts.size(), 1);
    EXPECT_TRUE(alts.first().impending);
    EXPECT_EQ(face.triggers.size(), 1);
}

TEST_F(ImpendingTest, ImpendedEntersWithFourTimeCountersAndIsNotACreature)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *card = put(p, "Test Overlord", ZoneNames::STACK);
    ASSERT_NE(card, nullptr);
    const Response_PayCost response = pay(p, card, true, 4);
    EXPECT_TRUE(response.paid());
    EXPECT_EQ(pool(p, "w"), 0) << "{2}{W}{W} charged, not {5}{W}{W}";
    EXPECT_TRUE(card->isImpended());
    EXPECT_TRUE(enter(p, card).isEmpty());
    ASSERT_TRUE(in(p, ZoneNames::TABLE, card));
    EXPECT_TRUE(card->isImpended()) << "the record survives the stack to the battlefield";
    EXPECT_EQ(timeCounters(card), 4);
    EXPECT_FALSE(typesOf(card).contains(QStringLiteral("Creature")));
    EXPECT_TRUE(typesOf(card).contains(QStringLiteral("Enchantment")));
}

TEST_F(ImpendingTest, OneTimeCounterIsRemovedEachOwnEndStepAndItBecomesACreatureAtZero)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *card = castOverlord(p, true);
    ASSERT_NE(card, nullptr);
    for (int expected = 3; expected >= 0; --expected) {
        game->setActivePhase(kEndStep);
        for (Server_Card *offer : offers(p)) {
            resolveCard(p, offer);
        }
        EXPECT_EQ(timeCounters(card), expected);
        EXPECT_EQ(typesOf(card).contains(QStringLiteral("Creature")), expected == 0) << expected;
        newTurnOf(p);
    }
    // At zero no more ticks are offered and the record stays.
    game->setActivePhase(kEndStep);
    EXPECT_TRUE(offers(p).isEmpty());
    EXPECT_EQ(timeCounters(card), 0);
}

TEST_F(ImpendingTest, CastNormallyItIsACreatureWithNoCounters)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *card = castOverlord(p, false);
    ASSERT_NE(card, nullptr);
    EXPECT_FALSE(card->isImpended());
    EXPECT_EQ(timeCounters(card), 0);
    EXPECT_TRUE(typesOf(card).contains(QStringLiteral("Creature")));
    game->setActivePhase(kEndStep);
    EXPECT_TRUE(offers(p).isEmpty());
}

TEST_F(ImpendingTest, ImpendingTypeLossIsNotABoardWideTypeChange)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *card = castOverlord(p, false);
    ASSERT_NE(card, nullptr);
    EXPECT_FALSE(serverrules::anyTypeChangingStatic({players[0], players[1]}, server.library))
        << "the selector reads no card type, so the layer-4 removal is decided in layer order";
}

TEST_F(ImpendingTest, UndoingThePaymentClearsTheRecord)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *card = put(p, "Test Overlord", ZoneNames::STACK);
    ASSERT_NE(card, nullptr);
    ASSERT_TRUE(pay(p, card, true, 4).paid());
    ASSERT_TRUE(card->isImpended());
    Command_UndoMana undo;
    ResponseContainer rc(0);
    GameEventStorage ges;
    p->cmdUndoMana(undo, rc, ges);
    EXPECT_FALSE(card->isImpended());
}

TEST_F(ImpendingTest, LeavingTheBattlefieldClearsTheRecord)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *card = castOverlord(p, true);
    ASSERT_NE(card, nullptr);
    move(p, card, ZoneNames::TABLE, ZoneNames::GRAVE);
    EXPECT_FALSE(card->isImpended());
}

} // namespace
