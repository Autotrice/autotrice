/** @file t8_496_what_happened_this_turn_activations_land_plays_test.cpp
 *  @brief T8-496: What happened this turn - activations (with their kinds and origin zone), land plays (with facts
 *         and origin), casts since your own last turn began, lands tapped for mana, and a Play pool that shares a
 *         name with this turn's casts. Made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_abilities.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_play_permissions.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
#include "movecard_test_fixture.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/player_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/turn_history.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

using movecard_test::LowestRng;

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
                const auto &notice = event.GetExtension(Event_GameLogNotice::ext);
                reasons += QString::fromStdString(notice.reason()) + QLatin1Char('\n');
                notices.append(notice.notice_type());
            }
        }
    }
    void sendProtocolItem(const RoomEvent &) override
    {
    }
    QString reasons;
    QList<int> notices;
};

using movecard_test::ScriptedServer;

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1\nTypes:Creature Bear\nPT:2/2\n"},
    {"gain", "Name:Test Gain\nManaCost:1\nTypes:Instant\nA:SP$ GainLife | Cost$ 1 | LifeAmount$ 3\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"walker", "Name:Test Walker\nManaCost:2 U\nTypes:Legendary Planeswalker Test\nLoyalty:4\n"
               "A:AB$ Draw | Cost$ AddCounter<1/LOYALTY> | Planeswalker$ True | NumCards$ 1\n"},
    {"cycler", "Name:Test Cycler\nManaCost:1\nTypes:Creature Test\nPT:1/1\nK:Cycling:1\n"},
    {"cycling_land", "Name:Test Cycling Land\nTypes:Land\nK:Cycling:1\nA:AB$ Mana | Cost$ T | Produced$ G\n"},
    {"mana_walker", "Name:Test Mana Walker\nManaCost:2 R\nTypes:Legendary Planeswalker Test\nLoyalty:4\n"
                    "A:AB$ Mana | Cost$ AddCounter<1/LOYALTY> | Planeswalker$ True | Produced$ R\n"},
    // Loyalty costs with no `Planeswalker$`: the cost alone makes them loyalty abilities (CR 606.1).
    {"bare_mana_walker", "Name:Test Bare Mana Walker\nManaCost:2 R\nTypes:Legendary Planeswalker Test\nLoyalty:4\n"
                         "A:AB$ Mana | Cost$ AddCounter<1/LOYALTY> | Produced$ R\n"},
    {"bare_walker", "Name:Test Bare Walker\nManaCost:2 U\nTypes:Legendary Planeswalker Test\nLoyalty:4\n"
                    "A:AB$ Draw | Cost$ AddCounter<1/LOYALTY> | NumCards$ 1\n"},
    {"flying_cycler", "Name:Test Flying Cycler\nManaCost:1\nTypes:Creature Test\nPT:1/1\nK:Flying\nK:Cycling:1\n"
                      "A:AB$ Draw | Cost$ T | NumCards$ 1\n"},
    {"loyalty_watcher", "Name:Test Loyalty Watcher\nManaCost:1\nTypes:Artifact\n"
                        "T:Mode$ AbilityCast | ValidActivatingPlayer$ You | ValidCard$ Card | "
                        "ValidSA$ Activated.Loyalty | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                        "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    // Pithing Needle's and Damping Matrix's restriction, on every card: only mana abilities stay.
    {"needle", "Name:Test Needle\nManaCost:1\nTypes:Artifact\n"
               "S:Mode$ CantBeActivated | ValidCard$ Card | ValidSA$ Activated.!ManaAbility\n"},
    // Adds mana but targets, so it is not a mana ability (CR 605.1a).
    {"targeting_rock", "Name:Test Targeting Rock\nManaCost:1\nTypes:Artifact\n"
                       "A:AB$ Mana | Cost$ T | Produced$ G | SubAbility$ DBLife\n"
                       "SVar:DBLife:DB$ GainLife | ValidTgts$ Player | LifeAmount$ 1\n"},
    // Hears every ability put on a stack or activated, mana abilities too.
    {"cast_watcher", "Name:Test Cast Watcher\nManaCost:1\nTypes:Artifact\n"
                     "T:Mode$ AbilityCast | ValidActivatingPlayer$ You | ValidCard$ Card | TriggerZones$ Battlefield | "
                     "Execute$ TrigLife\n"
                     "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    // Twinning Glass's line: a Play pool over the hand that shares a name with a spell cast this turn.
    {"glass", "Name:Test Glass\nManaCost:0\nTypes:Artifact\n"
              "A:AB$ Play | Cost$ 0 | Valid$ Card.nonLand+sharesNameWith ThisTurnCast | ValidZone$ Hand | "
              "ValidSA$ Spell | Controller$ You | WithoutManaCost$ True | Optional$ True\n"},
    // Concert Kaboomist's trigger, without the target.
    {"drummer", "Name:Test Drummer\nManaCost:1\nTypes:Creature Test\nPT:1/1\n"
                "T:Mode$ ChangesZone | ValidCard$ Card.Self | Origin$ Any | Destination$ Battlefield | "
                "Execute$ TrigDamage | TriggerDescription$ When this enters, it deals X damage to each opponent.\n"
                "SVar:TrigDamage:DB$ DealDamage | Defined$ Opponent | "
                "NumDmg$ Count$CastSinceBeginningOfYourLastTurn_Card.nonCreature+YouCtrl\n"},
    // Desolation's pay-off line, on a spell: players who tapped a land for mana this turn sacrifice a land.
    {"desolator", "Name:Test Desolator\nManaCost:1\nTypes:Sorcery\n"
                  "A:SP$ Sacrifice | Cost$ 0 | SacValid$ Land | Defined$ Player.TappedLandForManaThisTurn\n"},
    // A card with a tapXType cost to test double-counting fix.
    {"tapper", "Name:Test Tapper\nManaCost:2\nTypes:Artifact\n"
               "A:AB$ Pump | Cost$ tapXType<1/Creature> | Defined$ Self | NumAtt$ +2 | NumDef$ +1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear",
                             "Test Bear",
                             "Test Bear",
                             "Test Gain",
                             "Test Gain",
                             "Test Gain",
                             "Test Gain",
                             "Test Gain",
                             "Test Gain",
                             "Test Drummer",
                             "Test Cycler",
                             "Test Glass",
                             "Test Desolator",
                             "Test Desolator",
                             "Test Walker",
                             "Test Cycling Land",
                             "Test Cycling Land",
                             "Test Mana Walker",
                             "Test Bare Mana Walker",
                             "Test Bare Walker",
                             "Test Flying Cycler",
                             "Test Flying Cycler",
                             "Test Loyalty Watcher",
                             "Test Needle",
                             "Test Targeting Rock",
                             "Test Cast Watcher",
                             "Test Tapper"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 12; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class WhatHappenedThisTurnTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    static constexpr int kMaxSeats = 3;
    ServerInfo_User users[kMaxSeats];
    QuietUserInterface *uis[kMaxSeats] = {};
    Server_Game *game = nullptr;
    Server_Player *players[kMaxSeats] = {}; // null past the seats of this game
    ResponseContainer rc{0};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (int i = 0; i < kMaxSeats; ++i) {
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

    void startGame(int seats = 2)
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = seats,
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
        for (int i = 0; i < seats; ++i) {
            game->addPlayer(uis[i], rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < seats; ++i) {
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

    /// Puts the first card called @p name from the library into @p to, outside any command.
    Server_Card *place(Server_Player *player, const QString &name, const char *to)
    {
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        for (int i = 0; i < deck->getCards().size(); ++i) {
            Server_Card *card = deck->getCards().at(i);
            if (card->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // a library is addressed by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, zone(player, to), 0, 0), Response::RespOk);
                return card;
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    GameCommand moveCommand(const Server_Player *from,
                            const char *fromZone,
                            Server_Card *card,
                            const Server_Player *to,
                            const char *toZone)
    {
        GameCommand command;
        auto *move = command.MutableExtension(Command_MoveCard::ext);
        move->set_start_player_id(from->getPlayerId());
        move->set_start_zone(fromZone);
        move->set_target_player_id(to->getPlayerId());
        move->set_target_zone(toZone);
        move->set_x(0);
        move->set_y(0);
        move->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        return command;
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode move(Server_Player *mover,
                                const Server_Player *from,
                                const char *fromZone,
                                Server_Card *card,
                                const Server_Player *to,
                                const char *toZone)
    {
        return send(mover, moveCommand(from, fromZone, card, to, toZone));
    }

    Response::ResponseCode nextTurn(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_NextTurn::ext);
        return send(player, command);
    }

    /// Casts the first card called @p name from @p player's hand (put there first).
    void cast(Server_Player *player, const QString &name)
    {
        Server_Card *card = place(player, name, ZoneNames::HAND);
        ASSERT_NE(card, nullptr);
        ASSERT_EQ(move(player, player, ZoneNames::HAND, card, player, ZoneNames::STACK), Response::RespOk);
    }

    std::optional<int> castsSinceLastTurn(Server_Player *player)
    {
        return eval(player, "Count$CastSinceBeginningOfYourLastTurn_Card");
    }

    /// Takes entries back, each by the player it belongs to, until @p player's turn is the current one again.
    void rewindToTurnOf(const Server_Player *player)
    {
        for (int i = 0; i < 40 && game->turn().getActivePlayer() != player->getPlayerId(); ++i) {
            ASSERT_GT(game->resolveRecordCount(), 0);
            const int owner = game->resolveRecordAt(game->resolveRecordCount() - 1).casterPlayerId;
            GameCommand command;
            command.MutableExtension(Command_UndoResolve::ext);
            ASSERT_EQ(send(owner == players[1]->getPlayerId() ? players[1] : players[0], command), Response::RespOk);
        }
        ASSERT_EQ(game->turn().getActivePlayer(), player->getPlayerId());
    }

    Response::ResponseCode activate(Server_Player *player,
                                    Server_Card *card,
                                    int index,
                                    bool payCost = false,
                                    bool cycle = false,
                                    const char *zoneName = "table")
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        cmd.set_ability_index(index);
        cmd.set_pay_cost(payCost);
        cmd.set_cycle(cycle);
        cmd.set_zone(zoneName);
        GameEventStorage ges;
        return player->cmdActivateAbility(cmd, rc, ges);
    }

    Response::ResponseCode tapForMana(Server_Player *player, const Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_TapForMana::ext);
        cmd->set_card_id(card->getId());
        cmd->set_ability_index(0);
        return send(player, command);
    }

    Response::ResponseCode resolve(Server_Player *player, Server_Card *card, Event_PromptRequest *prompt = nullptr)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        GameEventStorage ges;
        const Response::ResponseCode code = player->cmdResolveCard(cmd, rc, ges);
        ges.sendToGame(game);
        if (prompt) {
            *prompt = promptOf(ges);
        }
        return code;
    }

    /// The prompt a command asked (an event with no prompt when it asked none).
    static Event_PromptRequest promptOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_PromptRequest::ext)) {
                return event.GetExtension(Event_PromptRequest::ext);
            }
        }
        return Event_PromptRequest();
    }

    /// Answers @p request with the option indices @p options; @p next gets the prompt that answer asked, if any.
    Response::ResponseCode answerPrompt(Server_Player *player,
                                        const Event_PromptRequest &request,
                                        std::initializer_list<unsigned> options,
                                        Event_PromptRequest *next = nullptr)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(request.prompt().prompt_id());
        for (unsigned option : options) {
            cmd.add_option(option);
        }
        GameEventStorage ges;
        const Response::ResponseCode code = player->cmdPromptResponse(cmd, rc, ges);
        ges.sendToGame(game);
        if (next) {
            *next = promptOf(ges);
        }
        return code;
    }

    void addPool(Server_Player *player, const char *counter, int n)
    {
        for (Server_Counter *c : player->getCounters()) {
            if (c->getName() == QString::fromLatin1(counter)) {
                (void)c->setCount(c->getCount() + n);
            }
        }
    }

    serverrules::PlayPermission grant(const Server_Player *to, Server_Card *card)
    {
        serverrules::PlayPermission p;
        p.playerId = to->getPlayerId();
        p.cardPlayerId = card->getZone()->getPlayer()->getPlayerId();
        p.zone = card->getZone()->getName();
        p.cardId = card->getId();
        p.sourcePlayerId = to->getPlayerId();
        p.duration = serverrules::PlayDuration::ThisTurn;
        p.epoch = game->getTurnHistoryEpoch();
        p.card = card;
        game->getPlayBook().add(p);
        return p;
    }

    /// Evaluates a Forge count from @p player's side against the history now.
    std::optional<int> eval(Server_Player *player, const QString &expr)
    {
        const rules::CountExpr parsed = rules::CountExpr::parse(expr, {});
        EXPECT_TRUE(parsed.isSupported()) << expr.toStdString() << " " << parsed.unsupported.join(",").toStdString();
        rules::BoardView board;
        board.turnHistory = game->getTurnHistory();
        board.viewerId = player->getPlayerId();
        for (Server_Player *p : players) {
            if (p && p != player) {
                board.opponentIds.append(p->getPlayerId());
            }
        }
        return parsed.evaluate(board);
    }

    /// The support reasons of one Forge script face (empty when the server automates all of it).
    static QStringList faceReasons(const QString &text)
    {
        const rules::CardScript script = rules::CardScript::parse(text);
        if (script.faces.isEmpty()) {
            return {QStringLiteral("unparsed")};
        }
        const rules::FaceSupport support = rules::checkSupport(script.faces.first());
        QStringList reasons = support.vetoReasons;
        for (const rules::AbilitySupport &ability : support.abilities) {
            reasons += ability.reasons;
        }
        reasons.removeDuplicates();
        return reasons;
    }
};

TEST_F(WhatHappenedThisTurnTest, ActivationsAreCountedWithTheirKindsAndOriginZone)
{
    startGame();
    Server_Card *walker = place(players[0], "Test Walker", ZoneNames::TABLE);
    ASSERT_NE(walker, nullptr);
    ASSERT_EQ(activate(players[0], walker, 0), Response::RespOk);
    EXPECT_EQ(eval(players[0], "Count$ThisTurnActivated_Activated"), 1);
    EXPECT_EQ(eval(players[0], "Count$ThisTurnActivated_Activated.Loyalty+YouCtrl"), 1);
    EXPECT_EQ(eval(players[0], "Count$ThisTurnActivated_Activated.Cycling+YouCtrl"), 0);
    EXPECT_EQ(eval(players[1], "Count$ThisTurnActivated_Activated.Loyalty+YouCtrl"), 0);
    EXPECT_EQ(eval(players[1], "Count$ThisTurnActivated_Activated"), 1); // the selector decides whose

    // A card activated from a graveyard is read there: the origin zone is kept in the record.
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::GRAVE);
    ASSERT_NE(bear, nullptr);
    noteAbilityActivated(players[0], server.library, bear, nullptr, {QStringLiteral("Cycling")});
    EXPECT_EQ(eval(players[0], "Count$ThisTurnActivated_Activated.YouCtrl+inZoneGraveyard"), 1);
    EXPECT_EQ(eval(players[0], "Count$ThisTurnActivated_Activated.Cycling+YouCtrl"), 1);
    EXPECT_EQ(eval(players[0], "Count$ThisTurnActivated_Activated.Loyalty+YouCtrl"), 1);
}

TEST_F(WhatHappenedThisTurnTest, CyclingIsActivatedAndCounted)
{
    startGame();
    Server_Card *cycler = place(players[0], "Test Cycler", ZoneNames::HAND);
    ASSERT_NE(cycler, nullptr);
    addPool(players[0], "g", 2);
    ASSERT_EQ(activate(players[0], cycler, 0, true, true, "hand"), Response::RespOk);
    EXPECT_EQ(eval(players[0], "Count$ThisTurnActivated_Activated.Cycling+YouCtrl"), 1);
    EXPECT_EQ(eval(players[0], "Count$ThisTurnActivated_Activated.Cycling+inZoneGraveyard"), 0)
        << "it was activated from the hand";
}

// Issue #2846: a card's own cycling keyword is not the kind of the ability that was activated.
TEST_F(WhatHappenedThisTurnTest, TappingCyclingLandsForManaIsNotCycling)
{
    startGame();
    Server_Card *first = place(players[0], "Test Cycling Land", ZoneNames::TABLE);
    Server_Card *second = place(players[0], "Test Cycling Land", ZoneNames::TABLE);
    ASSERT_NE(first, nullptr);
    ASSERT_NE(second, nullptr);
    ASSERT_EQ(tapForMana(players[0], first), Response::RespOk);
    ASSERT_EQ(tapForMana(players[0], second), Response::RespOk);
    EXPECT_EQ(eval(players[0], "Count$ThisTurnActivated_Activated"), 2);
    EXPECT_EQ(eval(players[0], "Count$ThisTurnActivated_Activated.Cycling+YouCtrl"), 0);
}

TEST_F(WhatHappenedThisTurnTest, CyclingTwoCyclingCardsCountsTwo)
{
    startGame();
    addPool(players[0], "g", 2);
    for (int i = 0; i < 2; ++i) {
        Server_Card *land = place(players[0], "Test Cycling Land", ZoneNames::HAND);
        ASSERT_NE(land, nullptr);
        ASSERT_EQ(activate(players[0], land, 0, true, true, "hand"), Response::RespOk);
    }
    EXPECT_EQ(eval(players[0], "Count$ThisTurnActivated_Activated.Cycling+YouCtrl"), 2);
}

// Issue #2846: the card's own keywords still count beside the activated ability's kinds.
TEST_F(WhatHappenedThisTurnTest, AKindAndACardKeywordAreReadTogether)
{
    startGame();
    addPool(players[0], "g", 1);
    Server_Card *cycled = place(players[0], "Test Flying Cycler", ZoneNames::HAND);
    Server_Card *creature = place(players[0], "Test Flying Cycler", ZoneNames::TABLE);
    ASSERT_NE(cycled, nullptr);
    ASSERT_NE(creature, nullptr);
    ASSERT_EQ(activate(players[0], cycled, 0, true, true, "hand"), Response::RespOk);
    EXPECT_EQ(eval(players[0], "Count$ThisTurnActivated_Activated.Cycling+withFlying+YouCtrl"), 1);
    ASSERT_EQ(activate(players[0], creature, 0, true), Response::RespOk) << uis[0]->reasons.toStdString();
    EXPECT_EQ(eval(players[0], "Count$ThisTurnActivated_Activated.YouCtrl+withFlying"), 2);
    EXPECT_EQ(eval(players[0], "Count$ThisTurnActivated_Activated.Cycling+withFlying+YouCtrl"), 1)
        << "its other ability is not cycling";
}

// Issue #2846: a planeswalker ability that adds mana is still a loyalty ability (The Chain Veil counts it).
TEST_F(WhatHappenedThisTurnTest, ALoyaltyManaAbilityIsALoyaltyActivation)
{
    startGame();
    ASSERT_NE(place(players[0], "Test Loyalty Watcher", ZoneNames::TABLE), nullptr);
    Server_Card *walker = place(players[0], "Test Mana Walker", ZoneNames::TABLE);
    ASSERT_NE(walker, nullptr);
    ASSERT_EQ(activate(players[0], walker, 0, true), Response::RespOk) << uis[0]->reasons.toStdString();
    EXPECT_EQ(eval(players[0], "Count$ThisTurnActivated_Activated.Loyalty+YouCtrl"), 1);
    int heard = 0;
    for (const Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
        heard += card->isOfferedTrigger() && card->getName() == QLatin1String("Test Loyalty Watcher");
    }
    EXPECT_EQ(heard, 1) << "Mode$ AbilityCast watching loyalty abilities hears it";
}

// Issue #2846: the loyalty cost, not `Planeswalker$`, is what makes it a loyalty ability and not a mana ability.
TEST_F(WhatHappenedThisTurnTest, ALoyaltyCostManaLineWithoutPlaneswalkerIsALoyaltyAbility)
{
    startGame();
    Server_Card *walker = place(players[0], "Test Bare Mana Walker", ZoneNames::TABLE);
    ASSERT_NE(walker, nullptr);
    EXPECT_NE(tapForMana(players[0], walker), Response::RespOk) << "it is not a mana ability";
    EXPECT_EQ(eval(players[0], "Count$ThisTurnActivated_Activated"), 0);
    ASSERT_EQ(activate(players[0], walker, 0, true), Response::RespOk) << uis[0]->reasons.toStdString();
    EXPECT_EQ(eval(players[0], "Count$ThisTurnActivated_Activated.Loyalty+YouCtrl"), 1);
    EXPECT_EQ(walker->getCounters().value(walker->counterIdForType(QStringLiteral("loyalty")), 0), 1);
    EXPECT_NE(activate(players[0], walker, 0, true), Response::RespOk) << "one loyalty ability a turn";
}

TEST_F(WhatHappenedThisTurnTest, ALoyaltyCostLineWithoutPlaneswalkerIsCountedAsLoyalty)
{
    startGame();
    Server_Card *walker = place(players[0], "Test Bare Walker", ZoneNames::TABLE);
    ASSERT_NE(walker, nullptr);
    ASSERT_EQ(activate(players[0], walker, 0, true), Response::RespOk) << uis[0]->reasons.toStdString();
    EXPECT_EQ(eval(players[0], "Count$ThisTurnActivated_Activated.Loyalty+YouCtrl"), 1);
    EXPECT_NE(activate(players[0], walker, 0, true), Response::RespOk) << "one loyalty ability a turn";
}

// CR 605.1a: `Activated.!ManaAbility` forbids a loyalty ability that adds mana, with or without `Planeswalker$`.
TEST_F(WhatHappenedThisTurnTest, ANonManaAbilityBanForbidsALoyaltyAbilityThatAddsMana)
{
    startGame();
    ASSERT_NE(place(players[1], "Test Needle", ZoneNames::TABLE), nullptr);
    for (const char *name : {"Test Mana Walker", "Test Bare Mana Walker"}) {
        Server_Card *walker = place(players[0], name, ZoneNames::TABLE);
        ASSERT_NE(walker, nullptr);
        EXPECT_NE(activate(players[0], walker, 0, true), Response::RespOk) << name;
        EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().isEmpty()) << name;
        EXPECT_EQ(walker->getCounters().value(walker->counterIdForType(QStringLiteral("loyalty")), 0), 0) << name;
    }
    Server_Card *land = place(players[0], "Test Cycling Land", ZoneNames::TABLE);
    ASSERT_NE(land, nullptr);
    EXPECT_EQ(tapForMana(players[0], land), Response::RespOk) << "an ordinary mana ability is still allowed";
    EXPECT_TRUE(land->getTapped());
}

TEST_F(WhatHappenedThisTurnTest, ANonManaAbilityBanForbidsAManaLineThatTargets)
{
    startGame();
    ASSERT_NE(place(players[1], "Test Needle", ZoneNames::TABLE), nullptr);
    Server_Card *rock = place(players[0], "Test Targeting Rock", ZoneNames::TABLE);
    ASSERT_NE(rock, nullptr);
    EXPECT_NE(activate(players[0], rock, 0, true), Response::RespOk);
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().isEmpty());
    EXPECT_FALSE(rock->getTapped());
}

// CR 605.1a: a Mana line that targets is no mana ability, so it is an activated ability like any other.
TEST_F(WhatHappenedThisTurnTest, AManaLineThatTargetsIsAnActivation)
{
    startGame();
    ASSERT_NE(place(players[0], "Test Cast Watcher", ZoneNames::TABLE), nullptr);
    Server_Card *rock = place(players[0], "Test Targeting Rock", ZoneNames::TABLE);
    ASSERT_NE(rock, nullptr);
    ASSERT_EQ(activate(players[0], rock, 0, true), Response::RespOk) << uis[0]->reasons.toStdString();
    EXPECT_EQ(eval(players[0], "Count$ThisTurnActivated_Activated"), 1);
    int heard = 0;
    for (const Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
        heard += card->isOfferedTrigger() && card->getName() == QLatin1String("Test Cast Watcher");
    }
    EXPECT_EQ(heard, 1) << "Mode$ AbilityCast hears it";
}

// A mana ability is noted once, by the tap-for-mana path.
TEST_F(WhatHappenedThisTurnTest, ATappedManaAbilityIsNotedOnce)
{
    startGame();
    ASSERT_NE(place(players[0], "Test Cast Watcher", ZoneNames::TABLE), nullptr);
    Server_Card *land = place(players[0], "Test Cycling Land", ZoneNames::TABLE);
    ASSERT_NE(land, nullptr);
    EXPECT_NE(activate(players[0], land, 0, true), Response::RespOk) << "a mana ability is tapped for mana";
    EXPECT_EQ(eval(players[0], "Count$ThisTurnActivated_Activated"), 0);
    ASSERT_EQ(tapForMana(players[0], land), Response::RespOk);
    EXPECT_EQ(eval(players[0], "Count$ThisTurnActivated_Activated"), 1);
    int heard = 0;
    for (const Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
        heard += card->isOfferedTrigger() && card->getName() == QLatin1String("Test Cast Watcher");
    }
    EXPECT_EQ(heard, 1);
}

TEST_F(WhatHappenedThisTurnTest, ATakenBackActivationLeavesTheRecord)
{
    startGame();
    Server_Card *walker = place(players[0], "Test Walker", ZoneNames::TABLE);
    ASSERT_NE(walker, nullptr);
    const auto before = game->getTurnHistory();
    const int epoch = game->getTurnHistoryEpoch();
    ASSERT_EQ(activate(players[0], walker, 0), Response::RespOk);
    EXPECT_EQ(eval(players[0], "Count$ThisTurnActivated_Activated"), 1);
    // The undo paths put the history back as it was before the command.
    game->restoreTurnHistory(before, epoch);
    EXPECT_EQ(eval(players[0], "Count$ThisTurnActivated_Activated"), 0);
}

TEST_F(WhatHappenedThisTurnTest, LandPlaysKeepTheirOriginAndOwner)
{
    startGame();
    Server_Card *own = place(players[0], "Forest", ZoneNames::HAND);
    ASSERT_NE(own, nullptr);
    ASSERT_EQ(move(players[0], players[0], ZoneNames::HAND, own, players[0], ZoneNames::TABLE), Response::RespOk);
    EXPECT_EQ(eval(players[0], "PlayerCountPropertyYou$LandsPlayed"), 1);
    EXPECT_EQ(eval(players[0], "PlayerCountPropertyYou$LandsPlayed Card.inRealZoneHand"), 1);
    EXPECT_EQ(eval(players[0], "PlayerCountPropertyYou$LandsPlayed Card.inRealZoneExile"), 0);

    // Another player's land play is not yours: PlayerCountPropertyYou$ is viewer-scoped.
    Server_Card *theirHand = place(players[1], "Forest", ZoneNames::HAND);
    ASSERT_NE(theirHand, nullptr);
    ASSERT_EQ(move(players[1], players[1], ZoneNames::HAND, theirHand, players[1], ZoneNames::TABLE), Response::RespOk);
    EXPECT_EQ(eval(players[0], "PlayerCountPropertyYou$LandsPlayed Card.inRealZoneHand"), 1);
    EXPECT_EQ(eval(players[1], "PlayerCountPropertyYou$LandsPlayed Card.inRealZoneHand"), 1);

    // Another player's land played from exile through a permission.
    Server_Card *theirs = place(players[1], "Forest", ZoneNames::EXILE);
    ASSERT_NE(theirs, nullptr);
    grant(players[0], theirs);
    ASSERT_EQ(move(players[0], players[1], ZoneNames::EXILE, theirs, players[0], ZoneNames::TABLE), Response::RespOk);
    EXPECT_EQ(eval(players[0], "PlayerCountPropertyYou$LandsPlayed Card.inRealZoneExile"), 1);
    EXPECT_EQ(eval(players[0], "PlayerCountPropertyYou$LandsPlayed Card.!inRealZoneHand,Card.YouDontOwn"), 1);
    // Their land played by you is your play, not theirs.
    EXPECT_EQ(eval(players[1], "PlayerCountPropertyYou$LandsPlayed Card.inRealZoneExile"), 0);
    EXPECT_EQ(eval(players[1], "PlayerCountPropertyYou$LandsPlayed Card.YouDontOwn"), 0);

    // Taken back: the entry is given back with the count.
    ASSERT_EQ(move(players[0], players[0], ZoneNames::TABLE, theirs, players[1], ZoneNames::EXILE), Response::RespOk);
    EXPECT_EQ(eval(players[0], "PlayerCountPropertyYou$LandsPlayed Card.inRealZoneExile"), 0);
    EXPECT_EQ(game->getTurnHistory()->landPlayList.size(), 2) << "the two hand plays stay";
    for (const rules::TurnLandPlay &play : game->getTurnHistory()->landPlayList) {
        EXPECT_NE(play.fromZone, QString(ZoneNames::EXILE)) << "the taken-back play left";
    }
}

TEST_F(WhatHappenedThisTurnTest, CastsSinceYourLastTurnCoverYourTurnAndTheOneBefore)
{
    startGame();
    cast(players[0], "Test Gain");
    cast(players[0], "Test Bear");
    cast(players[1], "Test Gain");
    EXPECT_EQ(castsSinceLastTurn(players[0]), 3);
    EXPECT_EQ(eval(players[0], "Count$CastSinceBeginningOfYourLastTurn_Card.nonCreature+YouCtrl"), 1);
    EXPECT_EQ(eval(players[1], "Count$CastSinceBeginningOfYourLastTurn_Card.nonCreature+YouCtrl"), 1);

    ASSERT_EQ(nextTurn(players[0]), Response::RespOk); // player 1's first turn begins
    EXPECT_EQ(castsSinceLastTurn(players[1]), 3) << "no last turn yet: nothing is dropped";
    EXPECT_EQ(castsSinceLastTurn(players[0]), 3) << "since player 0's turn, the last turn of the game";
    cast(players[0], "Test Gain");
    EXPECT_EQ(castsSinceLastTurn(players[0]), 4);

    ASSERT_EQ(nextTurn(players[1]), Response::RespOk); // player 0's second turn begins
    EXPECT_EQ(castsSinceLastTurn(players[0]), 4) << "player 0's last turn is their first one, not player 1's";
    EXPECT_EQ(castsSinceLastTurn(players[1]), 1) << "only what was cast since player 1's turn began";
    cast(players[0], "Test Gain");
    EXPECT_EQ(castsSinceLastTurn(players[0]), 5);

    ASSERT_EQ(nextTurn(players[0]), Response::RespOk); // player 0's second turn is their last turn now
    EXPECT_EQ(castsSinceLastTurn(players[0]), 1) << "the first turn and player 1's turn are too old";
    EXPECT_EQ(castsSinceLastTurn(players[1]), 2);
    ASSERT_EQ(nextTurn(players[1]), Response::RespOk);
    ASSERT_EQ(nextTurn(players[0]), Response::RespOk);
    EXPECT_EQ(castsSinceLastTurn(players[0]), 0) << "player 0 cast nothing during their third turn";
}

TEST_F(WhatHappenedThisTurnTest, CastsSinceYourLastTurnSpanEveryOtherPlayersTurn)
{
    startGame(3);
    cast(players[0], "Test Gain");
    ASSERT_EQ(nextTurn(players[0]), Response::RespOk);
    cast(players[1], "Test Gain");
    ASSERT_EQ(nextTurn(players[1]), Response::RespOk);
    EXPECT_EQ(castsSinceLastTurn(players[0]), 2) << "player 1's turn ending drops nothing for player 0";
    cast(players[2], "Test Gain");
    ASSERT_EQ(nextTurn(players[2]), Response::RespOk);
    ASSERT_EQ(game->turn().getActivePlayer(), players[0]->getPlayerId());
    EXPECT_EQ(castsSinceLastTurn(players[0]), 3);
    EXPECT_EQ(castsSinceLastTurn(players[1]), 2);
    EXPECT_EQ(castsSinceLastTurn(players[2]), 1);
}

TEST_F(WhatHappenedThisTurnTest, AnEnterTriggerCountsTheSpellsOfYourPreviousTurn)
{
    startGame();
    cast(players[0], "Test Gain");
    cast(players[0], "Test Gain");
    cast(players[1], "Test Gain");
    ASSERT_EQ(nextTurn(players[0]), Response::RespOk);
    ASSERT_EQ(nextTurn(players[1]), Response::RespOk);
    const int before = players[1]->getLifeTotal();
    Server_Card *drummer = place(players[0], "Test Drummer", ZoneNames::HAND);
    ASSERT_NE(drummer, nullptr);
    ASSERT_EQ(move(players[0], players[0], ZoneNames::HAND, drummer, players[0], ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(move(players[0], players[0], ZoneNames::STACK, drummer, players[0], ZoneNames::TABLE), Response::RespOk);
    Server_Card *trigger = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
        trigger = card->isOfferedTrigger() ? card : trigger;
    }
    ASSERT_NE(trigger, nullptr);
    ASSERT_EQ(resolve(players[0], trigger), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), before - 2);
}

TEST_F(WhatHappenedThisTurnTest, AnExtraTurnIsYourLastTurnOnceItEnds)
{
    startGame();
    cast(players[0], "Test Gain");
    cast(players[0], "Test Gain");
    game->addExtraTurns(players[0]->getPlayerId(), 1);
    ASSERT_EQ(nextTurn(players[0]), Response::RespOk);
    ASSERT_EQ(game->turn().getActivePlayer(), players[0]->getPlayerId());
    EXPECT_EQ(castsSinceLastTurn(players[0]), 2) << "the turn before the extra turn";
    cast(players[0], "Test Gain");
    EXPECT_EQ(castsSinceLastTurn(players[0]), 3);
    ASSERT_EQ(nextTurn(players[0]), Response::RespOk);
    ASSERT_EQ(game->turn().getActivePlayer(), players[1]->getPlayerId());
    EXPECT_EQ(castsSinceLastTurn(players[0]), 1) << "the extra turn";
    EXPECT_EQ(castsSinceLastTurn(players[1]), 3);
}

TEST_F(WhatHappenedThisTurnTest, UndoingATurnChangePutsTheCastsSinceYourLastTurnBack)
{
    startGame();
    cast(players[0], "Test Gain");
    ASSERT_EQ(nextTurn(players[0]), Response::RespOk);
    cast(players[1], "Test Gain");
    ASSERT_EQ(nextTurn(players[1]), Response::RespOk);
    cast(players[0], "Test Gain");
    ASSERT_EQ(castsSinceLastTurn(players[0]), 3);
    ASSERT_EQ(castsSinceLastTurn(players[1]), 2);

    rewindToTurnOf(players[1]);
    EXPECT_EQ(castsSinceLastTurn(players[0]), 2);
    EXPECT_EQ(castsSinceLastTurn(players[1]), 2) << "player 1 has no last turn again";
    rewindToTurnOf(players[0]);
    EXPECT_EQ(castsSinceLastTurn(players[0]), 1);
    EXPECT_EQ(castsSinceLastTurn(players[1]), 1);

    ASSERT_EQ(nextTurn(players[0]), Response::RespOk);
    ASSERT_EQ(nextTurn(players[1]), Response::RespOk);
    EXPECT_EQ(castsSinceLastTurn(players[0]), 1);
    EXPECT_EQ(castsSinceLastTurn(players[1]), 0);
}

TEST_F(WhatHappenedThisTurnTest, ANewGameStartsWithNoCastsFromTheOneBefore)
{
    startGame();
    cast(players[0], "Test Gain");
    cast(players[1], "Test Gain");
    GameCommand concede;
    concede.MutableExtension(Command_Concede::ext);
    ASSERT_EQ(send(players[1], concede), Response::RespOk);
    ASSERT_FALSE(game->getGameStarted());
    for (Server_Player *player : {players[0], players[1]}) {
        player->setReadyStart(true);
    }
    QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
    ASSERT_TRUE(game->getGameStarted());
    keepAllOpeningHands(game);
    EXPECT_EQ(castsSinceLastTurn(players[0]), 0);
    EXPECT_EQ(castsSinceLastTurn(players[1]), 0);
}

TEST_F(WhatHappenedThisTurnTest, ATakenBackCastLeavesThePerPlayerWindows)
{
    startGame();
    Server_Card *borrowed = place(players[1], "Test Gain", ZoneNames::EXILE);
    ASSERT_NE(borrowed, nullptr);
    grant(players[0], borrowed);
    ASSERT_EQ(move(players[0], players[1], ZoneNames::EXILE, borrowed, players[0], ZoneNames::STACK), Response::RespOk);
    EXPECT_EQ(eval(players[0], "Count$CastSinceBeginningOfYourLastTurn_Card"), 1);
    EXPECT_EQ(eval(players[1], "Count$CastSinceBeginningOfYourLastTurn_Card"), 1);
    // Taking the cast back is one undo: it leaves the turn's casts and every player's window.
    ASSERT_EQ(move(players[0], players[0], ZoneNames::STACK, borrowed, players[1], ZoneNames::EXILE), Response::RespOk);
    EXPECT_EQ(eval(players[0], "Count$CastSinceBeginningOfYourLastTurn_Card"), 0);
    EXPECT_EQ(eval(players[1], "Count$CastSinceBeginningOfYourLastTurn_Card"), 0);
}

TEST_F(WhatHappenedThisTurnTest, LandsTappedForManaAreRecordedForTheTurn)
{
    startGame();
    Server_Card *forest = place(players[0], "Forest", ZoneNames::TABLE);
    ASSERT_NE(forest, nullptr);
    game->noteTappedForMana(forest, players[0]->getPlayerId(), QStringLiteral("G"));
    EXPECT_TRUE(game->getTurnHistory()->tappedLandForMana.contains(players[0]->getPlayerId()));
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    game->noteTappedForMana(bear, players[1]->getPlayerId(), QStringLiteral("G"));
    EXPECT_FALSE(game->getTurnHistory()->tappedLandForMana.contains(players[1]->getPlayerId()))
        << "a creature is no land";
    ASSERT_EQ(nextTurn(players[0]), Response::RespOk);
    EXPECT_TRUE(game->getTurnHistory()->tappedLandForMana.isEmpty());
}

TEST_F(WhatHappenedThisTurnTest, DesolationSacrificesACreatureOfThePlayerWhoTappedALand)
{
    startGame();
    Server_Card *land = place(players[0], "Forest", ZoneNames::TABLE);
    ASSERT_NE(land, nullptr);
    Server_Card *spell = place(players[0], "Test Desolator", ZoneNames::HAND);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(move(players[0], players[0], ZoneNames::HAND, spell, players[0], ZoneNames::STACK), Response::RespOk);
    // Nobody has tapped a land for mana: the sacrifice names no player and nothing is sacrificed.
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_NE(land->getZone(), nullptr);
    EXPECT_EQ(land->getZone()->getName(), QString(ZoneNames::TABLE));

    game->noteTappedForMana(land, players[0]->getPlayerId(), QStringLiteral("G"));
    Server_Card *spell2 = place(players[0], "Test Desolator", ZoneNames::HAND);
    ASSERT_NE(spell2, nullptr);
    ASSERT_EQ(move(players[0], players[0], ZoneNames::HAND, spell2, players[0], ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell2), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCard(land->getId()), land)
        << "the player who tapped a land sacrifices one";
}

TEST_F(WhatHappenedThisTurnTest, APlayPoolSharesANameWithThisTurnsCasts)
{
    startGame();
    Server_Card *glass = place(players[0], "Test Glass", ZoneNames::TABLE);
    ASSERT_NE(glass, nullptr);
    // Two spells of the same name in hand: one is cast this turn, the other stays castable by the Glass.
    Server_Card *castFirst = place(players[0], "Test Gain", ZoneNames::HAND);
    Server_Card *kept = place(players[0], "Test Gain", ZoneNames::HAND);
    ASSERT_NE(castFirst, nullptr);
    ASSERT_NE(kept, nullptr);
    ASSERT_EQ(move(players[0], players[0], ZoneNames::HAND, castFirst, players[0], ZoneNames::STACK), Response::RespOk);
    ASSERT_FALSE(game->getTurnHistory()->casts.isEmpty());
    ASSERT_TRUE(game->getTurnHistory()->casts.first().spell.card.nameKnown) << "the cast record carries its name";
    ASSERT_EQ(activate(players[0], glass, 0), Response::RespOk);
    Server_Card *token = zone(players[0], ZoneNames::STACK)->getCards().last();
    ASSERT_TRUE(token->isOfferedAbility());
    Event_PromptRequest prompt;
    ASSERT_EQ(resolve(players[0], token, &prompt), Response::RespOk);
    ASSERT_TRUE(prompt.has_prompt()) << "the Optional$ Play asks first";
    EXPECT_EQ(prompt.prompt().kind(), ServerInfo_Prompt::CONFIRM);
    Event_PromptRequest next;
    ASSERT_EQ(answerPrompt(players[0], prompt, {0}, &next), Response::RespOk); // yes
    for (int i = 0; i < 3 && next.has_prompt(); ++i) {
        Event_PromptRequest after;
        ASSERT_EQ(answerPrompt(players[0], next, {0}, &after), Response::RespOk); // the lone card / yes
        next = after;
    }
    EXPECT_EQ(game->getTurnHistory()->casts.size(), 2)
        << "the pool card was cast; notices: " << uis[0]->reasons.toStdString();
    // The pool is the hand card sharing the cast spell's name: it was cast without paying.
    EXPECT_EQ(kept->getZone(), zone(players[0], ZoneNames::STACK));
}

TEST_F(WhatHappenedThisTurnTest, TheTwinningGlassLineIsSupportedAndNamesThisTurnCast)
{
    EXPECT_EQ(faceReasons(QStringLiteral(
                  "Name:Test Glass\nManaCost:0\nTypes:Artifact\n"
                  "A:AB$ Play | Cost$ 0 | Valid$ Card.nonLand+sharesNameWith ThisTurnCast | ValidZone$ Hand | "
                  "ValidSA$ Spell | Controller$ You | WithoutManaCost$ True | Optional$ True\n")),
              QStringList{});
    EXPECT_EQ(rules::PlayerSpec::parse(QStringLiteral("Player.TappedLandForManaThisTurn")).kind,
              rules::PlayerSpec::Kind::TappedLandForManaThisTurn);
}

TEST_F(WhatHappenedThisTurnTest, TapXTypeCostIsNotCountedAsAnExtraActivation)
{
    startGame();
    Server_Card *tapper = place(players[0], "Test Tapper", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(tapper, nullptr);
    ASSERT_NE(bear, nullptr);

    ASSERT_EQ(activate(players[0], tapper, 0, true), Response::RespOk) << uis[0]->reasons.toStdString();
    Server_Card *token = zone(players[0], ZoneNames::STACK)->getCards().last();
    ASSERT_TRUE(token->isOfferedAbility());

    // Pay the cost: tapXType<1/Creature> asks which creature to tap.
    Command_PayCost payCmd;
    payCmd.set_card_id(token->getId());
    GameEventStorage payGes;
    ASSERT_EQ(players[0]->cmdPayCost(payCmd, rc, payGes), Response::RespOk);

    const PendingResolve *prompt = game->getPendingResolve();
    ASSERT_NE(prompt, nullptr);
    ASSERT_FALSE(prompt->spec.options.isEmpty());

    Command_PromptResponse cmd;
    cmd.set_prompt_id(prompt->promptId);
    cmd.add_option(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdPromptResponse(cmd, rc, ges), Response::RespOk);
    ges.sendToGame(game);

    EXPECT_TRUE(bear->getTapped());
    EXPECT_EQ(eval(players[0], "Count$ThisTurnActivated_Activated"), 1)
        << "tapping a creature for the cost should not add a second activation";
}

} // namespace
