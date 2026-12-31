/** @file count_resolved_amount_test.cpp
 *  @brief Count$ResolvedThisTurn (which resolution of this ability this turn it is) and TriggerCount$Amount (counters
 *         put on, monstrosity N, cards a ChangesZoneAll trigger matched).
 *  @ingroup Tests
 */

#include "game/effect_support_board_eval.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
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
#include <iostream>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_inc_counter.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_joined.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_game_state_changed.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/server_message.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/protocol/pb/session_event.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/ability_grant.h>
#include <libcockatrice/rules/alt_cast_spec.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/flow_spec.h>
#include <libcockatrice/rules/keyword_grant.h>
#include <libcockatrice/rules/optional_attack_cost.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_spec.h>
#include <libcockatrice/rules/triggers/chapter.h>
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
    void sendProtocolItem(const GameEventContainer &container) override
    {
        for (const GameEvent &event : container.event_list()) {
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                notices.append(event.GetExtension(Event_GameLogNotice::ext).notice_type());
            }
        }
    }
    QList<int> notices;
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

class ReconnectServer : public FakeServer
{
public:
    using Server::addRoom;
    rules::CardScriptLibrary library;
    int getMaxGameInactivityTime() const override
    {
        return 120;
    }
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"host", "Name:Test Host\nManaCost:2\nTypes:Creature Bear\nPT:1/1\n"
             "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature.Other+YouCtrl | "
             "TriggerZones$ Battlefield | Execute$ TrigLife\n"
             "A:AB$ GainLife | Cost$ 0 | LifeAmount$ X\n"
             "SVar:TrigLife:DB$ GainLife | LifeAmount$ X\n"
             "SVar:X:Count$ResolvedThisTurn\n"},
    // The shape of Elrond, Lord of Rivendell: the second effect stops the resolve to ask.
    {"tempter", "Name:Test Tempter\nManaCost:2\nTypes:Creature Elf\nPT:1/1\n"
                "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature.Other+YouCtrl | "
                "TriggerZones$ Battlefield | Execute$ TrigLife\n"
                "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1 | SubAbility$ DBNext\n"
                "SVar:DBNext:DB$ RingTemptsYou | ConditionCheckSVar$ X | ConditionSVarCompare$ EQ2\n"
                "SVar:X:Count$ResolvedThisTurn\n"},
    {"reaper", "Name:Test Reaper\nManaCost:2\nTypes:Creature Elf\nPT:1/1\n"
               "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature.Other+YouCtrl | "
               "TriggerZones$ Battlefield | Execute$ TrigLife\n"
               "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1 | SubAbility$ DBNext\n"
               "SVar:DBNext:DB$ Sacrifice | Defined$ You | SacValid$ Creature.Bear | ConditionCheckSVar$ X | "
               "ConditionSVarCompare$ EQ2\n"
               "SVar:X:Count$ResolvedThisTurn\n"},
    {"grower", "Name:Test Grower\nManaCost:2\nTypes:Creature Bear\nPT:1/1\n"
               "T:Mode$ CounterAddedOnce | ValidCard$ Card.Self | CounterType$ P1P1 | TriggerZones$ Battlefield | "
               "Execute$ TrigLife\n"
               "A:AB$ PutCounter | Cost$ 0 | Defined$ Self | CounterType$ P1P1 | CounterNum$ 3\n"
               "SVar:TrigLife:DB$ GainLife | LifeAmount$ X\n"
               "SVar:X:TriggerCount$Amount\n"},
    {"hydra", "Name:Test Hydra\nManaCost:2\nTypes:Creature Bear\nPT:1/1\n"
              "A:AB$ PutCounter | Cost$ 0 | Monstrosity$ 4\n"
              "T:Mode$ BecomeMonstrous | ValidCard$ Card.Self | TriggerZones$ Battlefield | Execute$ TrigLife\n"
              "SVar:TrigLife:DB$ GainLife | LifeAmount$ X\n"
              "SVar:X:TriggerCount$Amount\n"},
    {"mourner", "Name:Test Mourner\nManaCost:2\nTypes:Enchantment\n"
                "T:Mode$ ChangesZoneAll | Origin$ Battlefield | Destination$ Graveyard | ValidCards$ Creature.YouCtrl "
                "| TriggerZones$ Battlefield | Execute$ TrigLife\n"
                "SVar:TrigLife:DB$ GainLife | LifeAmount$ X\n"
                "SVar:X:TriggerCount$Amount/Twice\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (const char *name : {"Test Host", "Test Tempter", "Test Reaper", "Test Grower", "Test Hydra", "Test Mourner"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class CountResolvedAmountTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ReconnectServer server;
    Server_Room *room = nullptr;
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    bool commanderRules = false;
    Server_Player *players[2] = {};
    ResponseContainer rc{0};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        room = new Server_Room(0, 0, "Main", "", "", "", false, "", {}, &server);
        server.addRoom(room);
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
                          .commanderRules = commanderRules,
                          .automateCardEffects = true};
        game = new Server_Game(config, room);
        room->addGame(game);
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
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// A card called @p name in @p player's hand (moved there from the library when it is not already in it).
    static Server_Card *inHand(Server_Player *player, const QString &name)
    {
        for (Server_Card *card : zone(player, ZoneNames::HAND)->getCards()) {
            if (card->getName() == name) {
                return card;
            }
        }
        const QList<Server_Card *> cards = zone(player, ZoneNames::DECK)->getCards();
        for (int index = 0; index < cards.size(); ++index) {
            if (cards[index]->getName() != name) {
                continue;
            }
            const QList<Server_Card *> before = zone(player, ZoneNames::HAND)->getCards();
            CardToMove move;
            move.set_card_id(index); // hidden zones address a card by position
            GameEventStorage ges;
            EXPECT_EQ(
                player->moveCard(ges, zone(player, ZoneNames::DECK), {&move}, zone(player, ZoneNames::HAND), 0, 0),
                Response::RespOk);
            for (Server_Card *card : zone(player, ZoneNames::HAND)->getCards()) {
                if (!before.contains(card)) {
                    return card;
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode undoCmd(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        return send(player, command);
    }

    Response::ResponseCode
    moveCmd(Server_Player *player, const QList<Server_Card *> &cards, const char *from, const char *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        for (const Server_Card *card : cards) {
            cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        }
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        return send(player, command);
    }

    Response::ResponseCode resolveCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ResolveCard::ext);
        cmd->set_card_id(card->getId());
        return send(player, command);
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

    int life(Server_Player *player) const
    {
        return player->getCounters().value(0)->getCount();
    }

    /// Puts the named watcher on the battlefield without a command (so it offers nothing).
    Server_Card *watcher(const QString &name)
    {
        Server_Card *card = inHand(players[0], name);
        EXPECT_NE(card, nullptr);
        if (!card) {
            return nullptr;
        }
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        EXPECT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::HAND), {&move},
                                       zone(players[0], ZoneNames::TABLE), 0, 0),
                  Response::RespOk);
        return card;
    }

    /// A Test Bear enters the battlefield from the hand by a move command; the offers made are left on the stack.
    void bearEnters()
    {
        Server_Card *bear = inHand(players[0], QStringLiteral("Test Bear"));
        ASSERT_NE(bear, nullptr);
        ASSERT_EQ(moveCmd(players[0], {bear}, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    }

    void resolveOnlyOffer(int expectedGain)
    {
        ASSERT_EQ(offers(players[0]).size(), 1);
        const int before = life(players[0]);
        ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
        EXPECT_EQ(life(players[0]), before + expectedGain);
    }

    /// Resolves the trigger @p name has when a creature enters, three times in one turn: only the second resolution
    /// asks. It asks after its first effect ran, so the resolve paused; that is still one resolution.
    void onlyTheSecondResolutionAsks(const QString &name)
    {
        startGame();
        ASSERT_NE(watcher(name), nullptr);
        bearEnters();
        resolveOnlyOffer(1);
        ASSERT_EQ(game->getPendingResolve(), nullptr) << "the first resolution";

        bearEnters();
        resolveOnlyOffer(1);
        ASSERT_NE(game->getPendingResolve(), nullptr) << "the second resolution";
        // Undone while it waits, it is not counted: resolved again, it is the second once more.
        ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
        ASSERT_EQ(game->getPendingResolve(), nullptr);
        resolveOnlyOffer(1);
        ASSERT_NE(game->getPendingResolve(), nullptr) << "the second resolution, again";
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(game->getPendingResolve()->promptId);
        cmd->add_option(1);
        ASSERT_EQ(send(players[0], command), Response::RespOk);
        ASSERT_EQ(game->getPendingResolve(), nullptr);

        bearEnters();
        resolveOnlyOffer(1);
        EXPECT_EQ(game->getPendingResolve(), nullptr) << "the third resolution";
    }

    void activate(Server_Card *source)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
        cmd->set_card_id(source->getId());
        cmd->set_ability_index(0);
        ASSERT_EQ(send(players[0], command), Response::RespOk);
    }

    /// Resolves the activated ability on top of the stack.
    void resolveAbility()
    {
        const QList<Server_Card *> stack = zone(players[0], ZoneNames::STACK)->getCards();
        ASSERT_FALSE(stack.isEmpty());
        ASSERT_EQ(resolveCmd(players[0], stack.last()), Response::RespOk);
    }
};

TEST_F(CountResolvedAmountTest, ResolvedThisTurnCountsThisResolutionAndResetsEachTurn)
{
    startGame();
    ASSERT_NE(watcher("Test Host"), nullptr);
    bearEnters();
    resolveOnlyOffer(1);
    bearEnters();
    resolveOnlyOffer(2);
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    resolveOnlyOffer(2); // the undone resolution does not count
    game->nextTurn();
    bearEnters();
    resolveOnlyOffer(1);
}

TEST_F(CountResolvedAmountTest, AResolveThatPausesForTheRingBearerIsOneResolution)
{
    commanderRules = true; // the Ring needs a command zone
    onlyTheSecondResolutionAsks("Test Tempter");
}

TEST_F(CountResolvedAmountTest, AResolveThatPausesForASacrificeIsOneResolution)
{
    onlyTheSecondResolutionAsks("Test Reaper");
}

TEST_F(CountResolvedAmountTest, ActivatedAbilityIsCountedApartFromTheTrigger)
{
    startGame();
    Server_Card *host = watcher("Test Host");
    ASSERT_NE(host, nullptr);
    bearEnters();
    resolveOnlyOffer(1);
    int before = life(players[0]);
    activate(host);
    resolveAbility();
    EXPECT_EQ(life(players[0]), before + 1);
    activate(host);
    resolveAbility();
    EXPECT_EQ(life(players[0]), before + 3);
}

TEST_F(CountResolvedAmountTest, NonPrintedOfferSentinelsLeaveResolvedThisTurnUnset)
{
    startGame();
    Server_Card *host = watcher("Test Host");
    ASSERT_NE(host, nullptr);
    activate(host);
    resolveAbility(); // increments resolvedAbilityKey(0) = 300000 on host

    const QMap<QString, QString> svars{{"X", "Count$ResolvedThisTurn"}};
    Server_CardZone *stack = zone(players[0], ZoneNames::STACK);
    ASSERT_NE(stack, nullptr);
    Server_Card *probe = inHand(players[0], QStringLiteral("Test Bear"));
    ASSERT_NE(probe, nullptr);
    ASSERT_EQ(moveCmd(players[0], {probe}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);

    EffectPlanContext ctx;
    ctx.game = game;
    ctx.caster = players[0];
    ctx.library = &server.library;
    ctx.spell = probe;
    ctx.svars = &svars;
    ctx.sourcePermanent = host;
    ctx.players = {players[0], players[1]};

    int value = -1;
    // Printed ability 0 already resolved once this turn, so the next resolution sees 2; printed trigger 0 sees 1.
    probe->setOfferedAbility(0, host);
    EXPECT_TRUE(effectsupport::evalAmount(QStringLiteral("X"), ctx, &value));
    EXPECT_EQ(value, 2);

    probe->setOfferedAbility(-1, nullptr);
    probe->setOfferedTrigger(0, host);
    EXPECT_TRUE(effectsupport::evalAmount(QStringLiteral("X"), ctx, &value));
    EXPECT_EQ(value, 1);

    // Granted ability and every non-T: trigger sentinel (including Effect offers at 100000 that previously collided
    // with resolvedAbilityKey(0) = 300000) must leave ResolvedThisTurn unset.
    probe->setOfferedAbility(rules::kGrantedAbilityOffer, host);
    EXPECT_FALSE(effectsupport::evalAmount(QStringLiteral("X"), ctx, &value));

    probe->setOfferedAbility(-1, nullptr);
    for (int sentinel : {rules::effectTriggerOfferIndex(0, 0), rules::kChapterOfferBase, rules::kReadAheadOffer,
                         rules::kLoreOffer, rules::kTypeCyclingOfferBase, rules::kWardOfferBase,
                         rules::kImmediateTriggerOffer, rules::kGrantedTriggerOffer, rules::kAttackCostOffer}) {
        probe->setOfferedTrigger(sentinel, host);
        EXPECT_FALSE(effectsupport::evalAmount(QStringLiteral("X"), ctx, &value)) << "sentinel=" << sentinel;
    }
}

TEST_F(CountResolvedAmountTest, CounterAddedOnceAmountIsTheCountersPutOn)
{
    startGame();
    Server_Card *grower = watcher("Test Grower");
    ASSERT_NE(grower, nullptr);
    activate(grower);
    resolveAbility();
    resolveOnlyOffer(3);
}

TEST_F(CountResolvedAmountTest, BecomeMonstrousAmountIsTheMonstrosityNumber)
{
    startGame();
    Server_Card *hydra = watcher("Test Hydra");
    ASSERT_NE(hydra, nullptr);
    activate(hydra);
    resolveAbility();
    resolveOnlyOffer(4);
}

TEST_F(CountResolvedAmountTest, ChangesZoneAllAmountIsTheMatchedCards)
{
    startGame();
    ASSERT_NE(watcher("Test Mourner"), nullptr);
    Server_Card *first = watcher("Test Bear");
    Server_Card *second = watcher("Test Bear");
    ASSERT_NE(first, second);
    ASSERT_EQ(moveCmd(players[0], {first, second}, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    resolveOnlyOffer(4); // two creatures, /Twice
}

TEST(CountResolvedAmountSupport, TriggerAmountNeedsAModeThatFillsIt)
{
    const QMap<QString, QString> svars{{"X", "TriggerCount$Amount"}};
    const rules::CountExpr expr = rules::CountExpr::parseAmount("X", svars);
    ASSERT_TRUE(expr.isSupported());
    EXPECT_TRUE(rules::triggerValuesReadable(expr, rules::triggerScopeFor(rules::TriggerSpec::Event::ChangesZoneAll)));
    EXPECT_FALSE(rules::triggerValuesReadable(expr, rules::triggerScopeFor(rules::TriggerSpec::Event::Attacks)));
}

TEST(CountResolvedAmountSupport, TriggeredTargetPlayerStatNeedsADamageTrigger)
{
    const QMap<QString, QString> svars{{"X", "TriggeredTarget$LifeTotal/HalfUp"}};
    const rules::CountExpr expr = rules::CountExpr::parseAmount("X", svars);
    ASSERT_TRUE(expr.isSupported());
    EXPECT_TRUE(rules::triggerValuesReadable(expr, rules::triggerScopeFor(rules::TriggerSpec::Event::DamageDone)));
    EXPECT_FALSE(rules::triggerValuesReadable(expr, rules::triggerScopeFor(rules::TriggerSpec::Event::Attacks)));
    // The phase player's own stats are a different gate.
    const rules::CountExpr phase = rules::CountExpr::parseAmount("TriggeredPlayer$LifeTotal", {});
    EXPECT_FALSE(rules::triggerValuesReadable(phase, rules::triggerScopeFor(rules::TriggerSpec::Event::DamageDone)));
}

} // namespace
