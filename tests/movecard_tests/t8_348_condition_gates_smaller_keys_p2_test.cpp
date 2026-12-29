/** @file t8_348_condition_gates_smaller_keys_p2_test.cpp
 *  @brief T8-348 condition gates, smaller keys (part 2 of 4): the ChangeTargets conditions
 *         (`ConditionTargetValidTargeting$`, `ConditionTargetsSingleTarget$`) and a fight's mark a later activation
 *         reads (`FoughtThisTurn`). Made-up cards and SVars.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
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
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/change_targets.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is referenced by the server_remote library; each movecard test provides one definition.
RNG_Abstract *rng = nullptr;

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

/// A server with a card script library, as Servatrice has when game/forge_cardsfolder is set.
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
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"relic", "Name:Test Relic\nManaCost:2\nTypes:Artifact\n"},
    // Meddle: change the target only if the spell's one target is a creature.
    {"meddle", "Name:Test Meddle\nManaCost:U\nTypes:Instant\n"
               "A:SP$ ChangeTargets | TargetType$ Spell | ValidTgts$ Card | "
               "ConditionTargetValidTargeting$ Creature.inZoneBattlefield | ConditionTargetsSingleTarget$ True | "
               "TargetRestriction$ Creature.Other\n"},
    // Quicksilver Dragon: the spell's one target must be this permanent.
    {"drake", "Name:Test Drake\nManaCost:2 U\nTypes:Creature Drake\nPT:2/2\n"
              "A:AB$ ChangeTargets | Cost$ 0 | TargetType$ Spell | ValidTgts$ Card | "
              "ConditionTargetValidTargeting$ Card.Self | ConditionTargetsSingleTarget$ True | "
              "TargetRestriction$ Creature.Other\n"},
    // Emissary of Grudges: the spell must target you or a permanent you control.
    {"envoy", "Name:Test Envoy\nManaCost:2\nTypes:Artifact\n"
              "A:AB$ ChangeTargets | Cost$ 0 | TargetType$ Spell | ValidTgts$ Card | "
              "ConditionTargetValidTargeting$ Permanent.YouCtrl+inRealZoneBattlefield,You\n"},
    // Boxing Ring: the activation gate reads whether a creature you control fought this turn.
    {"ring", "Name:Test Ring\nManaCost:1 G\nTypes:Artifact\n"
             "A:AB$ Token | Cost$ 0 | TokenScript$ c_a_treasure_sac | IsPresent$ Creature.YouCtrl+FoughtThisTurn\n"},
    {"fighter", "Name:Test Fighter\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"
                "A:AB$ Fight | Cost$ 0 | Defined$ Self | ValidTgts$ Creature.YouDontCtrl | TargetMin$ 0 | "
                "TargetMax$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Bolt", "Test Bolt", "Test Bear", "Test Bear", "Test Bear", "Test Meddle", "Test Meddle", "Test Drake",
          "Test Envoy", "Test Ring", "Test Fighter", "Test Relic", "Test Relic"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ConditionGatesSmallerKeysP2Test : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};
    ResponseContainer rc{0};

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
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the library or hand to @p to (a zone name) outside any command.
    static Server_Card *place(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::DECK, ZoneNames::HAND}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int index = 0; index < cards.size(); ++index) {
                if (cards[index]->getName() != name || from == to) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(index); // hidden zones address a card by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *card : zone(player, to)->getCards()) {
                    if (!before.contains(card)) {
                        return card;
                    }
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

    Response::ResponseCode activateCmd(Server_Player *player, Server_Card *card, int index = 0)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
        cmd->set_card_id(card->getId());
        cmd->set_ability_index(index);
        return send(player, command);
    }

    Response::ResponseCode resolveCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ResolveCard::ext);
        cmd->set_card_id(card->getId());
        return send(player, command);
    }

    Response::ResponseCode arrowTo(Server_Player *from, Server_Card *source, Server_Player *to, Server_Card *target)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(from->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(source->getId());
        cmd->set_target_player_id(to->getPlayerId());
        if (target) {
            cmd->set_target_zone(target->getZone()->getName().toStdString());
            cmd->set_target_card_id(target->getId());
        }
        return send(from, command);
    }

    static QList<Server_Arrow *> arrowsFrom(Server_Player *player, const Server_Card *card)
    {
        QList<Server_Arrow *> result;
        for (Server_Arrow *arrow : player->getArrows()) {
            if (arrow->getStartCard() == card) {
                result.append(arrow);
            }
        }
        return result;
    }

    /// The offered ability token of @p card on @p player's stack, or null.
    static Server_Card *offeredAbility(Server_Player *player)
    {
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedAbility()) {
                return card;
            }
        }
        return nullptr;
    }

    /// Answers the open prompt with the option naming @p card on the battlefield (its first option), or with nothing
    /// when @p card is null.
    void answerPrompt(Server_Card *card)
    {
        ASSERT_NE(game->getPendingResolve(), nullptr);
        Command_PromptResponse answer;
        answer.set_prompt_id(game->getPendingResolve()->promptId);
        if (card) {
            const auto &options = game->getPendingResolve()->spec.options;
            for (int i = 0; i < options.size(); ++i) {
                if (options[i].cardId == card->getId()) {
                    answer.add_option(unsigned(i));
                    break;
                }
            }
        }
        GameEventStorage done;
        ASSERT_EQ(players[0]->cmdPromptResponse(answer, rc, done), Response::RespOk);
    }
};

} // namespace

// The parser reads the two condition keys as conditions, not as unknown parameters.
TEST(ChangeTargetsConditionSpecTest, ReadsConditionTargetKeys)
{
    rules::ChangeTargetsSpec spec;
    ASSERT_TRUE(rules::ChangeTargetsSpec::parse(
        rules::ScriptAbility::parse("SP$ ChangeTargets | TargetType$ Spell | ValidTgts$ Card | "
                                    "ConditionTargetValidTargeting$ Creature.inZoneBattlefield | "
                                    "ConditionTargetsSingleTarget$ True"),
        spec));
    EXPECT_TRUE(spec.isSupported()) << spec.unsupported.join(",").toStdString();
    EXPECT_TRUE(spec.hasConditionTargeting());
    ASSERT_TRUE(spec.conditionSingleTarget.has_value());
    EXPECT_TRUE(*spec.conditionSingleTarget);
    EXPECT_FALSE(spec.hasTargeting()) << "the condition is not the TargetValidTargeting$ filter";

    ASSERT_TRUE(rules::ChangeTargetsSpec::parse(
        rules::ScriptAbility::parse("SP$ ChangeTargets | TargetType$ Spell | ValidTgts$ Card | "
                                    "ConditionTargetsSingleTarget$ False"),
        spec));
    EXPECT_TRUE(spec.isSupported()) << spec.unsupported.join(",").toStdString();
    ASSERT_TRUE(spec.conditionSingleTarget.has_value());
    EXPECT_FALSE(*spec.conditionSingleTarget);
    EXPECT_FALSE(spec.hasConditionTargeting());

    ASSERT_TRUE(rules::ChangeTargetsSpec::parse(
        rules::ScriptAbility::parse("SP$ ChangeTargets | TargetType$ Spell | ValidTgts$ Card | "
                                    "ConditionTargetsSingleTarget$ Sometimes"),
        spec));
    EXPECT_FALSE(spec.isSupported());

    ASSERT_TRUE(rules::ChangeTargetsSpec::parse(
        rules::ScriptAbility::parse(
            "SP$ ChangeTargets | TargetType$ Spell | ValidTgts$ Card | ConditionTargetValidTargeting$ Creature.cmcLEX"),
        spec));
    EXPECT_FALSE(spec.isSupported()) << "an unreadable selector is still refused";
}

// Meddle: the spell's one target is a creature, so the target is changed.
TEST_F(ConditionGatesSmallerKeysP2Test, ChangeTargetsRunsWhenTheSingleTargetIsACreature)
{
    startGame();
    Server_Card *bear = place(players[2], "Test Bear", ZoneNames::TABLE);
    Server_Card *other = place(players[2], "Test Bear", ZoneNames::TABLE);
    Server_Card *bolt = place(players[0], "Test Bolt", ZoneNames::HAND);
    Server_Card *meddle = place(players[0], "Test Meddle", ZoneNames::HAND);
    ASSERT_TRUE(bear && other && bolt && meddle);
    ASSERT_EQ(moveCmd(players[0], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], bolt, players[2], bear), Response::RespOk);
    ASSERT_EQ(moveCmd(players[0], {meddle}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], meddle, players[0], bolt), Response::RespOk);

    ASSERT_EQ(resolveCmd(players[0], meddle), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the condition holds, so a new target is asked for";
    answerPrompt(other);
    const QList<Server_Arrow *> arrows = arrowsFrom(players[0], bolt);
    ASSERT_EQ(arrows.size(), 1);
    EXPECT_EQ(arrows.first()->getTargetItem(), other);
}

// Meddle: the spell's one target is a player, not a creature, so the link does nothing and still resolves.
TEST_F(ConditionGatesSmallerKeysP2Test, ChangeTargetsDoesNothingWhenTheTargetIsNotACreature)
{
    startGame();
    Server_Card *bear = place(players[2], "Test Bear", ZoneNames::TABLE);
    Server_Card *bolt = place(players[0], "Test Bolt", ZoneNames::HAND);
    Server_Card *meddle = place(players[0], "Test Meddle", ZoneNames::HAND);
    ASSERT_TRUE(bear && bolt && meddle);
    ASSERT_EQ(moveCmd(players[0], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], bolt, players[1], nullptr), Response::RespOk);
    ASSERT_EQ(moveCmd(players[0], {meddle}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], meddle, players[0], bolt), Response::RespOk);

    ASSERT_EQ(resolveCmd(players[0], meddle), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "no prompt: the condition fails";
    EXPECT_FALSE(zone(players[0], ZoneNames::STACK)->getCards().contains(meddle)) << "the link still resolved";
    const QList<Server_Arrow *> arrows = arrowsFrom(players[0], bolt);
    ASSERT_EQ(arrows.size(), 1);
    EXPECT_EQ(arrows.first()->getTargetItem(), players[1]) << "nothing changed";
}

// Meddle: the spell has two targets, so ConditionTargetsSingleTarget$ fails.
TEST_F(ConditionGatesSmallerKeysP2Test, ChangeTargetsDoesNothingWhenTheSpellHasSeveralTargets)
{
    startGame();
    Server_Card *first = place(players[2], "Test Bear", ZoneNames::TABLE);
    Server_Card *second = place(players[2], "Test Bear", ZoneNames::TABLE);
    Server_Card *third = place(players[2], "Test Bear", ZoneNames::TABLE);
    Server_Card *bolt = place(players[0], "Test Bolt", ZoneNames::HAND);
    Server_Card *meddle = place(players[0], "Test Meddle", ZoneNames::HAND);
    ASSERT_TRUE(first && second && third && bolt && meddle);
    ASSERT_EQ(moveCmd(players[0], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], bolt, players[2], first), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], bolt, players[2], second), Response::RespOk);
    ASSERT_EQ(moveCmd(players[0], {meddle}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], meddle, players[0], bolt), Response::RespOk);

    ASSERT_EQ(resolveCmd(players[0], meddle), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "no prompt: two targets";
    QList<Server_ArrowTarget *> targets;
    for (Server_Arrow *arrow : arrowsFrom(players[0], bolt)) {
        targets.append(arrow->getTargetItem());
    }
    EXPECT_EQ(targets.size(), 2) << "both targets are unchanged";
    EXPECT_TRUE(targets.contains(first));
    EXPECT_TRUE(targets.contains(second));
}

// Quicksilver Dragon: the spell's one target is this permanent, so the target is changed.
TEST_F(ConditionGatesSmallerKeysP2Test, ChangeTargetsReadsSelfOfTheSourcePermanent)
{
    startGame();
    Server_Card *drake = place(players[0], "Test Drake", ZoneNames::TABLE);
    Server_Card *other = place(players[2], "Test Bear", ZoneNames::TABLE);
    Server_Card *bolt = place(players[0], "Test Bolt", ZoneNames::HAND);
    ASSERT_TRUE(drake && other && bolt);
    ASSERT_EQ(moveCmd(players[0], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], bolt, players[0], drake), Response::RespOk);

    ASSERT_EQ(activateCmd(players[0], drake), Response::RespOk);
    Server_Card *ability = offeredAbility(players[0]);
    ASSERT_NE(ability, nullptr);
    ASSERT_EQ(arrowTo(players[0], ability, players[0], bolt), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], ability), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the bolt targets the Drake, so a new target is asked for";
    answerPrompt(other);
    const QList<Server_Arrow *> arrows = arrowsFrom(players[0], bolt);
    ASSERT_EQ(arrows.size(), 1);
    EXPECT_EQ(arrows.first()->getTargetItem(), other);
}

// Quicksilver Dragon: the spell's target is another creature, not this permanent.
TEST_F(ConditionGatesSmallerKeysP2Test, ChangeTargetsDoesNothingWhenSelfIsNotTheTarget)
{
    startGame();
    Server_Card *drake = place(players[0], "Test Drake", ZoneNames::TABLE);
    Server_Card *bear = place(players[2], "Test Bear", ZoneNames::TABLE);
    Server_Card *other = place(players[2], "Test Bear", ZoneNames::TABLE);
    Server_Card *bolt = place(players[0], "Test Bolt", ZoneNames::HAND);
    ASSERT_TRUE(drake && bear && other && bolt);
    ASSERT_EQ(moveCmd(players[0], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], bolt, players[2], bear), Response::RespOk);

    ASSERT_EQ(activateCmd(players[0], drake), Response::RespOk);
    Server_Card *ability = offeredAbility(players[0]);
    ASSERT_NE(ability, nullptr);
    ASSERT_EQ(arrowTo(players[0], ability, players[0], bolt), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], ability), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "the bolt does not target the Drake";
    const QList<Server_Arrow *> arrows = arrowsFrom(players[0], bolt);
    ASSERT_EQ(arrows.size(), 1);
    EXPECT_EQ(arrows.first()->getTargetItem(), bear) << "nothing changed";
}

// Emissary of Grudges: the spell targets you, so the player word alternative matches.
TEST_F(ConditionGatesSmallerKeysP2Test, ChangeTargetsReadsAPlayerTarget)
{
    startGame();
    Server_Card *envoy = place(players[0], "Test Envoy", ZoneNames::TABLE);
    Server_Card *bear = place(players[2], "Test Bear", ZoneNames::TABLE);
    Server_Card *bolt = place(players[0], "Test Bolt", ZoneNames::HAND);
    ASSERT_TRUE(envoy && bear && bolt);
    ASSERT_EQ(moveCmd(players[0], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], bolt, players[0], nullptr), Response::RespOk); // the bolt targets you

    ASSERT_EQ(activateCmd(players[0], envoy), Response::RespOk);
    Server_Card *ability = offeredAbility(players[0]);
    ASSERT_NE(ability, nullptr);
    ASSERT_EQ(arrowTo(players[0], ability, players[0], bolt), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], ability), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the bolt targets you, so its target is offered";
    answerPrompt(bear);
    const QList<Server_Arrow *> arrows = arrowsFrom(players[0], bolt);
    ASSERT_EQ(arrows.size(), 1);
    EXPECT_EQ(arrows.first()->getTargetItem(), bear);
}

// Emissary of Grudges: the spell targets an opponent's permanent, not you and nothing you control.
TEST_F(ConditionGatesSmallerKeysP2Test, ChangeTargetsDoesNothingWhenTheTargetIsNotYours)
{
    startGame();
    Server_Card *envoy = place(players[0], "Test Envoy", ZoneNames::TABLE);
    Server_Card *theirs = place(players[2], "Test Bear", ZoneNames::TABLE);
    Server_Card *other = place(players[2], "Test Bear", ZoneNames::TABLE);
    Server_Card *bolt = place(players[0], "Test Bolt", ZoneNames::HAND);
    ASSERT_TRUE(envoy && theirs && other && bolt);
    ASSERT_EQ(moveCmd(players[0], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], bolt, players[2], theirs), Response::RespOk);

    ASSERT_EQ(activateCmd(players[0], envoy), Response::RespOk);
    Server_Card *ability = offeredAbility(players[0]);
    ASSERT_NE(ability, nullptr);
    ASSERT_EQ(arrowTo(players[0], ability, players[0], bolt), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], ability), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    const QList<Server_Arrow *> arrows = arrowsFrom(players[0], bolt);
    ASSERT_EQ(arrows.size(), 1);
    EXPECT_EQ(arrows.first()->getTargetItem(), theirs);
}
