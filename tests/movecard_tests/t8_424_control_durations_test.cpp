/** @file t8_424_control_durations_test.cpp
 *  @brief TRAIN-T8-424-CONTROL-DURATIONS: a mass take that lasts while its source stays on the battlefield
 *         (`LoseControl$ LoseControl,LeavesPlay`, The Wretched's shape), the forms that still stay manual, and the
 *         end of the take when the source leaves, changes controller or untaps. Made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/control_spec.h>
#include <libcockatrice/rules/script_support.h>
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

const char *kScripts[][2] = {
    // The Wretched's shape: take every matching permanent while the source stays (a take of a blocking creature).
    {"wretch", "Name:Test Wretch\nManaCost:1 U\nTypes:Creature Horror\nPT:1/1\n"
               "A:AB$ GainControl | Cost$ 0 | AllValid$ Creature.OppCtrl | LoseControl$ LoseControl,LeavesPlay\n"},
    {"untapkeep", "Name:Test Untap Keep\nManaCost:1 U\nTypes:Creature Horror\nPT:1/1\n"
                  "A:AB$ GainControl | Cost$ 0 | AllValid$ Creature.OppCtrl | LoseControl$ Untap,LeavesPlay\n"},
    {"phasewretch", "Name:Test Phase Wretch\nManaCost:1 U\nTypes:Creature Horror\nPT:1/1\n"
                    "T:Mode$ Phase | Phase$ EndCombat | ValidPlayer$ You | TriggerZones$ Battlefield | "
                    "Execute$ DBWretch\n"
                    "SVar:DBWretch:DB$ GainControl | AllValid$ Card.blockingSource | "
                    "LoseControl$ LoseControl,LeavesPlay\n"},
    {"steal", "Name:Test Steal\nManaCost:1 U\nTypes:Sorcery\nA:SP$ GainControl | ValidTgts$ Creature\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 8; ++i) {
        for (const char *name : {"Test Wretch", "Test Untap Keep", "Test Phase Wretch", "Test Steal", "Test Bear"}) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class T8424ControlDurationsTest : public ::testing::Test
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
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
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

    void startGame()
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
                          .commanderRules = false,
                          .automateCardEffects = true};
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

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static QString refusalOf(const GameEventStorage &ges)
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

    /// Whether @p card is on @p player's battlefield.
    static bool controls(Server_Player *player, Server_Card *card)
    {
        return player->getZones().value(ZoneNames::TABLE)->getCards().contains(card);
    }

    /// Activates ability 0 of @p source and resolves it; returns the resolve code.
    Response::ResponseCode activateAndResolve(Server_Player *player, Server_Card *source)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(source->getId());
        cmd.set_ability_index(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode code = player->cmdActivateAbility(cmd, rc, ges);
        if (code != Response::RespOk) {
            return code;
        }
        Server_Card *ability = player->getZones().value(ZoneNames::STACK)->getCards().last();
        return resolve(player, ability, ges);
    }

    /// Activates ability 0 of @p source and leaves it on the stack; returns it.
    Server_Card *activate(Server_Player *player, Server_Card *source)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(source->getId());
        cmd.set_ability_index(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
        return player->getZones().value(ZoneNames::STACK)->getCards().last();
    }

    /// Casts @p spell at @p target: puts it on the stack with an arrow and resolves it.
    Response::ResponseCode castAt(Server_Player *caster, const QString &spell, Server_Card *target)
    {
        Server_Card *onStack = put(caster, spell, ZoneNames::STACK);
        Command_CreateArrow cmd;
        cmd.set_start_player_id(caster->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(onStack->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(caster->cmdCreateArrow(cmd, rc, ges), Response::RespOk);
        return resolve(caster, onStack, ges);
    }

    /// A client's Command_MoveCard of one card, so the statics recompute that follows every command runs.
    static void moveByCommand(Server_Player *player, Server_Card *card, const char *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(card->getZone()->getName().toStdString());
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
    }

    static void setTappedByCommand(Server_Player *player, Server_Card *card, bool tapped)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_SetCardAttr::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(card->getId());
        cmd->set_attribute(AttrTapped);
        cmd->set_attr_value(tapped ? "1" : "0");
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
    }

    /// The offered trigger on @p player's stack, or null.
    static Server_Card *offerOn(Server_Player *player)
    {
        for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return card;
            }
        }
        return nullptr;
    }

    /// Puts @p attacker in combat, blocked by @p blocker with the blocks settled.
    static void setCombat(Server_Game *game, Server_Card *attacker, Server_Card *blocker)
    {
        CombatAttack attack;
        attack.attackerPlayerId = attacker->getZone()->getPlayer()->getPlayerId();
        attack.attackerCardId = attacker->getId();
        attack.defenderPlayerId = blocker->getZone()->getPlayer()->getPlayerId();
        attack.blockers.append({blocker->getZone()->getPlayer()->getPlayerId(), blocker->getId()});
        attack.blocked = true;
        game->getCombat().setAttacks({attack});
        game->getCombat().setBlockersConfirmed(true);
    }
};

} // namespace

// The parser reads the while-source duration of a mass take: the same LoseControl reader as the single-card form.
TEST(ControlDurationsSpec, MassTakeWhileSourceIsRead)
{
    const rules::ControlSpec spec = rules::ControlSpec::parse(rules::ScriptAbility::parse(
        "DB$ GainControl | AllValid$ Creature.OppCtrl | LoseControl$ LoseControl,LeavesPlay"));
    EXPECT_TRUE(spec.isSupported()) << spec.reasons.join(",").toStdString();
    EXPECT_EQ(spec.duration, rules::ControlSpec::Duration::WhileSource);
    EXPECT_TRUE(spec.leavesPlay);
    EXPECT_TRUE(spec.loseControlCondition);
    EXPECT_FALSE(spec.endOfTurn);
    EXPECT_EQ(spec.loseControl, (QStringList{"LoseControl", "LeavesPlay"}));
    EXPECT_EQ(rules::checkAbilityLink(rules::ScriptAbility::parse(
                  "AB$ GainControl | AllValid$ Creature.OppCtrl | LoseControl$ LoseControl,LeavesPlay")),
              QStringList{});
}

// A static command check and any mix with EOT still stay manual; EOT alone keeps running.
TEST(ControlDurationsSpec, MassTakeStillRefusesStaticCommandCheckAndMixedDurations)
{
    const auto reasonsOf = [](const char *line) {
        return rules::checkAbilityLink(rules::ScriptAbility::parse(QString::fromLatin1(line))).join(",");
    };
    EXPECT_TRUE(reasonsOf("AB$ GainControl | AllValid$ Creature.OppCtrl | LoseControl$ StaticCommandCheck")
                    .contains("loseControl:StaticCommandCheck"));
    EXPECT_TRUE(reasonsOf("AB$ GainControl | AllValid$ Creature.OppCtrl | LoseControl$ EOT,LeavesPlay")
                    .contains("loseControl:combined"));
    EXPECT_TRUE(reasonsOf("AB$ GainControl | AllValid$ Creature.OppCtrl | LoseControl$ UntilTheEndOfYourNextTurn")
                    .contains("loseControl:UntilTheEndOfYourNextTurn"));
    EXPECT_EQ(reasonsOf("AB$ GainControl | AllValid$ Creature.OppCtrl | LoseControl$ EOT"), QString{});
    EXPECT_EQ(reasonsOf("AB$ GainControl | AllValid$ Creature.OppCtrl | Untap$ True | AddKWs$ Haste | "
                        "LoseControl$ EOT"),
              QString{});
}

// The whole face of the real card's shape (a phase trigger whose sub-ability is the mass take) is automated.
TEST(ControlDurationsSpec, TheWretchedShapeIsSupported)
{
    const QString text = QStringLiteral(
        "Name:Test Wretch\nManaCost:1 U\nTypes:Creature Horror\nPT:1/1\n"
        "T:Mode$ Phase | Phase$ EndCombat | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ DBWretch\n"
        "SVar:DBWretch:DB$ GainControl | AllValid$ Card.blockingSource | LoseControl$ LoseControl,LeavesPlay\n");
    const rules::FaceSupport support = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_TRUE(support.abilities[0].supported)
        << support.abilities[0].reasons.join(",").toStdString() << " / " << support.vetoReasons.join(",").toStdString();
}

TEST_F(T8424ControlDurationsTest, MassTakeWhileSourceEndsWhenTheSourceLeavesTheBattlefield)
{
    startGame();
    Server_Card *taken = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *wretch = put(players[0], "Test Wretch", ZoneNames::TABLE);
    ASSERT_NE(wretch, nullptr);
    ASSERT_EQ(activateAndResolve(players[0], wretch), Response::RespOk);
    EXPECT_TRUE(controls(players[0], taken));
    // Not tied to a turn: two turn ends later it is still taken.
    game->setActivePlayer(1);
    game->setActivePlayer(2);
    EXPECT_TRUE(controls(players[0], taken));
    moveByCommand(players[0], wretch, ZoneNames::GRAVE);
    EXPECT_TRUE(controls(players[1], taken));
    EXPECT_TRUE(game->getControlEffects().isEmpty());
}

TEST_F(T8424ControlDurationsTest, MassTakeWhileSourceEndsWhenTheSourceChangesController)
{
    startGame();
    Server_Card *taken = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *wretch = put(players[0], "Test Wretch", ZoneNames::TABLE);
    ASSERT_EQ(activateAndResolve(players[0], wretch), Response::RespOk);
    ASSERT_TRUE(controls(players[0], taken));
    ASSERT_EQ(castAt(players[2], "Test Steal", wretch), Response::RespOk);
    GameEventStorage after; // the statics recompute a client's resolve command ends with
    game->recomputeStatics(after);
    EXPECT_TRUE(controls(players[2], wretch));
    EXPECT_TRUE(controls(players[1], taken));
}

TEST_F(T8424ControlDurationsTest, MassTakeWhileSourceChangedBeforeResolutionDoesNothing)
{
    startGame();
    Server_Card *taken = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *wretch = put(players[0], "Test Wretch", ZoneNames::TABLE);
    Server_Card *ability = activate(players[0], wretch);
    ASSERT_EQ(castAt(players[2], "Test Steal", wretch), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], ability, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(controls(players[1], taken));
    for (const ControlEffect &entry : game->getControlEffects()) {
        EXPECT_NE(entry.subject.data(), taken) << "the take did nothing: no effect holds the creature";
    }
}

TEST_F(T8424ControlDurationsTest, MassTakeWhileSourceUndoGivesEveryTakenPermanentBack)
{
    startGame();
    Server_Card *first = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *second = put(players[2], "Test Bear", ZoneNames::TABLE);
    Server_Card *wretch = put(players[0], "Test Wretch", ZoneNames::TABLE);
    ASSERT_EQ(activateAndResolve(players[0], wretch), Response::RespOk);
    EXPECT_TRUE(controls(players[0], first));
    EXPECT_TRUE(controls(players[0], second));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(controls(players[1], first));
    EXPECT_TRUE(controls(players[2], second));
    EXPECT_TRUE(game->getControlEffects().isEmpty());
}

TEST_F(T8424ControlDurationsTest, MassTakeWhileSourceUntapConditionEndsWhenTheSourceUntaps)
{
    startGame();
    Server_Card *taken = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *keeper = put(players[0], "Test Untap Keep", ZoneNames::TABLE);
    setTappedByCommand(players[0], keeper, true);
    ASSERT_EQ(activateAndResolve(players[0], keeper), Response::RespOk);
    ASSERT_TRUE(controls(players[0], taken));
    setTappedByCommand(players[0], keeper, false);
    EXPECT_TRUE(controls(players[1], taken));
}

TEST_F(T8424ControlDurationsTest, MassTakeWhileSourceUntapConditionAlreadyUnmetDoesNothing)
{
    // CR 611.2b: "for as long as ... remains tapped" with the source untapped when the effect would begin.
    startGame();
    Server_Card *taken = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *keeper = put(players[0], "Test Untap Keep", ZoneNames::TABLE);
    ASSERT_FALSE(keeper->getTapped());
    ASSERT_EQ(activateAndResolve(players[0], keeper), Response::RespOk);
    EXPECT_TRUE(controls(players[1], taken));
    EXPECT_TRUE(game->getControlEffects().isEmpty());
}

// The real card's shape: the end-of-combat trigger takes the creature that blocks the source. The combat state is
// still live when the EndOfCombat duties run, so Card.blockingSource answers there; the take ends with the source.
TEST_F(T8424ControlDurationsTest, EndOfCombatTriggerTakesTheBlockerWhileTheSourceStays)
{
    startGame();
    Server_Card *wretch = put(players[0], "Test Phase Wretch", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(wretch, nullptr);
    ASSERT_NE(bear, nullptr);
    game->setActivePlayer(0);
    setCombat(game, wretch, bear);
    game->setActivePhase(combat::LAST_PHASE);
    Server_Card *trigger = offerOn(players[0]);
    ASSERT_NE(trigger, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], trigger, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(controls(players[0], bear)) << refusalOf(ges).toStdString();
    // The while-source take ends when its source leaves the battlefield.
    moveByCommand(players[0], wretch, ZoneNames::GRAVE);
    EXPECT_TRUE(controls(players[1], bear));
}

// The same take refuses, changing nothing, while the blocks are not settled: the selector answers Unknown.
TEST_F(T8424ControlDurationsTest, EndOfCombatTakeWithoutSettledBlocksChangesNothing)
{
    startGame();
    Server_Card *wretch = put(players[0], "Test Phase Wretch", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(wretch, nullptr);
    ASSERT_NE(bear, nullptr);
    CombatAttack attack;
    attack.attackerPlayerId = players[0]->getPlayerId();
    attack.attackerCardId = wretch->getId();
    attack.defenderPlayerId = players[1]->getPlayerId();
    attack.blockers.append({players[1]->getPlayerId(), bear->getId()});
    attack.blocked = true;
    game->setActivePlayer(0);
    game->getCombat().setAttacks({attack}); // blocks are still being chosen
    game->setActivePhase(combat::LAST_PHASE);
    Server_Card *trigger = offerOn(players[0]);
    ASSERT_NE(trigger, nullptr);
    GameEventStorage ges;
    // The selector answers Unknown with the blocks unsettled, so the take refuses and changes nothing.
    EXPECT_EQ(resolve(players[0], trigger, ges), Response::RespContextError);
    EXPECT_TRUE(controls(players[1], bear));
}
