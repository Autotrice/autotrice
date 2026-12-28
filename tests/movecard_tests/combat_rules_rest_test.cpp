/** @file combat_rules_rest_test.cpp
 *  @brief Combat statics in a three-player game: Lure-style hidden keywords, CantBlockUnless costs, the BlockRestrict
 *         cap and counted costs. All of it is advice; a block that only lacks its payment is never refused. The static
 *         lines are those of real Forge scripts on made-up cards.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_combat_restrictions.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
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
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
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

/// A server with a card script library, as Servatrice has when game/forge_cardsfolder is set.
class ScriptedServer : public FakeServer
{
public:
    rules::CardScriptLibrary library;
    bool hasLibrary = true;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return hasLibrary ? &library : nullptr;
    }
};

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"ogre", "Name:Test Ogre\nManaCost:2 R\nTypes:Creature Ogre\nPT:3/1\nK:Menace\n"},
    {"muzzle", "Name:Test Muzzle\nManaCost:G\nTypes:Instant\n"
               "A:SP$ Pump | ValidTgts$ Creature | KW$ HIDDEN CARDNAME can't block.\n"},
    {"lure", "Name:Test Lure\nManaCost:G\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
             "S:Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | AddHiddenKeyword$ All creatures "
             "able to block CARDNAME do so. | Description$ x\n"},
    {"bait", "Name:Test Bait\nManaCost:G\nTypes:Creature Bear\nPT:2/2\n"
             "S:Mode$ Continuous | Affected$ Card.Self | AddHiddenKeyword$ CARDNAME must be blocked if able.\n"},
    {"basilisk", "Name:Test Basilisk\nManaCost:G\nTypes:Creature Basilisk\nPT:4/5\n"
                 "S:Mode$ Continuous | AffectedDefined$ Self | AddHiddenKeyword$ All creatures able to block CARDNAME "
                 "do so. | Condition$ Threshold | Description$ x\n"},
    {"tithes", "Name:Test Tithes\nManaCost:W\nTypes:Creature Angel\nPT:3/5\n"
               "S:Mode$ CantBlockUnless | IsPresent$ Card.Self+attacking | ValidCard$ Creature | Cost$ 1\n"},
    {"rays", "Name:Test Rays\nManaCost:W\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
             "S:Mode$ CantBlockUnless | ValidCard$ Creature.AttachedBy | Cost$ 3\n"},
    {"presence", "Name:Test Presence\nManaCost:U\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
                 "S:Mode$ CantBlockUnless | ValidCard$ Creature | Attacker$ Creature.AttachedBy | Cost$ 3\n"},
    {"proto", "Name:Test Prototype\nManaCost:5\nTypes:Artifact Creature Myr\nPT:2/2\n"
              "S:Mode$ CantAttackUnless | ValidCard$ Card.Self | Cost$ Y | Description$ x\n"
              "S:Mode$ CantBlockUnless | ValidCard$ Card.Self | Cost$ Y\nSVar:Y:Count$CardCounters.P1P1\n"},
    {"cowed", "Name:Test Cowed\nManaCost:W\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
              "S:Mode$ CantBlockUnless | ValidCard$ Creature.AttachedBy | Cost$ Y\n"
              "SVar:Y:Count$ValidHand Card.YouOwn\n"},
    {"arbiter", "Name:Test Arbiter\nManaCost:4\nTypes:Artifact Creature Construct\nPT:1/5\n"
                "S:Mode$ BlockRestrict | MaxBlockers$ 1 | Description$ x\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 3; ++i) {
        for (const char *name : {"Test Muzzle", "Test Lure", "Test Bait", "Test Basilisk", "Test Tithes", "Test Rays",
                                 "Test Presence", "Test Prototype", "Test Cowed", "Test Arbiter", "Test Ogre"}) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class CombatRulesRestTest : public ::testing::Test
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

    void startGame(bool automate = true)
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
                          .automateCardEffects = automate};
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
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command, GameEventStorage &ges)
    {
        return player->processGameCommand(command, rc, ges);
    }

    /// Moves a card between zones with a client's Command_MoveCard, so the server recomputes afterwards.
    Server_Card *move(Server_Player *player, Server_Card *card, const char *toZone)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(card->getZone()->getName().toStdString());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(toZone);
        cmd->set_x(0);
        cmd->set_y(0);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        const QList<Server_Card *> before = zone(player, toZone)->getCards();
        GameEventStorage ges;
        EXPECT_EQ(send(player, command, ges), Response::RespOk);
        for (Server_Card *moved : zone(player, toZone)->getCards()) {
            if (!before.contains(moved)) {
                return moved;
            }
        }
        return nullptr;
    }

    /// Takes the first card called @p name from hand or library to @p to.
    Server_Card *put(Server_Player *player, const QString &name, const char *to)
    {
        Server_Card *inHand = nullptr;
        for (Server_Card *card : zone(player, ZoneNames::HAND)->getCards()) {
            if (card->getName() == name) {
                inHand = card;
                break;
            }
        }
        if (!inHand) {
            const QList<Server_Card *> deck = zone(player, ZoneNames::DECK)->getCards();
            for (int i = 0; i < deck.size() && !inHand; ++i) {
                if (deck[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, ZoneNames::HAND)->getCards();
                    CardToMove cardMove;
                    cardMove.set_card_id(i);
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, ZoneNames::DECK), {&cardMove},
                                               zone(player, ZoneNames::HAND), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, ZoneNames::HAND)->getCards()) {
                        if (!before.contains(moved)) {
                            inHand = moved;
                        }
                    }
                }
            }
        }
        if (!inHand) {
            ADD_FAILURE() << "no " << name.toStdString();
            return nullptr;
        }
        return move(player, inHand, to);
    }

    /// Casts @p spell for @p caster: onto the stack, an arrow to @p target (if any), then Command_ResolveCard.
    Response::ResponseCode cast(Server_Player *caster,
                                const QString &spell,
                                Server_Card *target,
                                GameEventStorage &ges,
                                Server_Card **spellOut = nullptr)
    {
        Server_Card *onStack = put(caster, spell, ZoneNames::STACK);
        if (spellOut) {
            *spellOut = onStack;
        }
        if (!onStack) {
            return Response::RespInternalError;
        }
        if (target) {
            Command_CreateArrow arrowCmd;
            arrowCmd.set_start_player_id(caster->getPlayerId());
            arrowCmd.set_start_zone(ZoneNames::STACK);
            arrowCmd.set_start_card_id(onStack->getId());
            arrowCmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
            arrowCmd.set_target_zone(ZoneNames::TABLE);
            arrowCmd.set_target_card_id(target->getId());
            GameEventStorage arrowGes;
            EXPECT_EQ(caster->cmdCreateArrow(arrowCmd, rc, arrowGes), Response::RespOk);
        }
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(onStack->getId());
        return send(caster, command, ges);
    }

    Response::ResponseCode undo(Server_Player *player, GameEventStorage &ges)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        return send(player, command, ges);
    }

    static bool resolved(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::CARD_RESOLVED) {
                return true;
            }
        }
        return false;
    }

    QStringList issues(const QList<CombatAttack> &attacks)
    {
        QStringList result;
        for (const CombatIssue &issue : combatRestrictionIssues(game, server.library, attacks, true)) {
            result.append(issue.reason);
        }
        return result;
    }

    static CombatAttack attackOf(const Server_Card *attacker, int attackerPlayer, int defender)
    {
        CombatAttack attack;
        attack.attackerPlayerId = attackerPlayer;
        attack.attackerCardId = attacker->getId();
        attack.defenderPlayerId = defender;
        return attack;
    }

    static int mentions(const QStringList &list, const QString &text)
    {
        int n = 0;
        for (const QString &entry : list) {
            n += entry.contains(text) ? 1 : 0;
        }
        return n;
    }

    /// Casts @p spell (with @p target when it takes one) and expects it to resolve.
    void castOk(const QString &spell, Server_Card *target)
    {
        GameEventStorage ges;
        ASSERT_EQ(cast(players[0], spell, target, ges), Response::RespOk);
        ASSERT_TRUE(resolved(ges)) << spell.toStdString();
    }

    /// Attaches @p aura (on @p player's side) to @p host with a client's Command_AttachCard.
    void attach(Server_Player *player, Server_Card *aura, Server_Card *host)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_AttachCard::ext);
        cmd->set_start_zone(aura->getZone()->getName().toStdString());
        cmd->set_card_id(aura->getId());
        cmd->set_target_player_id(host->getZone()->getPlayer()->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_target_card_id(host->getId());
        GameEventStorage ges;
        ASSERT_EQ(send(player, command, ges), Response::RespOk);
        ASSERT_EQ(aura->getParentCard(), host);
    }

    static CombatAttack blockedBy(CombatAttack attack, int player, const QList<Server_Card *> &blockers)
    {
        for (const Server_Card *blocker : blockers) {
            attack.blockers.append({player, blocker->getId()});
        }
        return attack;
    }

    BlockVerdict::Kind verdict(const CombatAttack &attack, const Server_Card *attacker, const Server_Card *blocker)
    {
        return blockVerdict(game, server.library, attack, attacker, blocker).kind;
    }
};

TEST_F(CombatRulesRestTest, LureFlagsEveryAbleCreatureOfTheAttackedPlayerOnly)
{
    startGame();
    Server_Card *attacker = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *one = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *two = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *bystander = put(players[2], "Test Bear", ZoneNames::TABLE);
    EXPECT_TRUE(issues({attackOf(attacker, 0, 1)}).isEmpty());
    Server_Card *lure = put(players[0], "Test Lure", ZoneNames::TABLE);
    attach(players[0], lure, attacker);
    EXPECT_EQ(mentions(issues({attackOf(attacker, 0, 1)}), "must block"), 2) << "not the third player's bear";
    EXPECT_EQ(mentions(issues({attackOf(attacker, 0, 2)}), "must block"), 1);
    EXPECT_EQ(mentions(issues({blockedBy(attackOf(attacker, 0, 1), 1, {one})}), "must block"), 1);
    EXPECT_TRUE(issues({blockedBy(attackOf(attacker, 0, 1), 1, {one, two})}).isEmpty());
    castOk("Test Muzzle", two);
    EXPECT_EQ(mentions(issues({attackOf(attacker, 0, 1)}), "must block"), 1) << "one that can't block isn't made to";
    GameEventStorage ges;
    ASSERT_EQ(undo(players[0], ges), Response::RespOk);
    EXPECT_EQ(mentions(issues({attackOf(attacker, 0, 1)}), "must block"), 2);
    bystander->setTapped(true);
    EXPECT_TRUE(issues({attackOf(attacker, 0, 2)}).isEmpty());
    move(players[0], lure, ZoneNames::GRAVE);
    EXPECT_TRUE(issues({attackOf(attacker, 0, 1)}).isEmpty()) << "the Aura left";
}

TEST_F(CombatRulesRestTest, AStaticMustBeBlockedNeedsOneBlocker)
{
    startGame();
    Server_Card *bait = put(players[0], "Test Bait", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Bear", ZoneNames::TABLE);
    EXPECT_EQ(mentions(issues({attackOf(bait, 0, 1)}), "must be blocked if able"), 1);
    EXPECT_TRUE(issues({attackOf(bait, 0, 2)}).isEmpty()) << "that player has no creature";
    EXPECT_TRUE(issues({blockedBy(attackOf(bait, 0, 1), 1, {bear})}).isEmpty());
}

TEST_F(CombatRulesRestTest, ThresholdGateFollowsTheControllersGraveyard)
{
    startGame();
    Server_Card *basilisk = put(players[0], "Test Basilisk", ZoneNames::TABLE);
    put(players[1], "Test Bear", ZoneNames::TABLE);
    for (int i = 0; i < 7; ++i) {
        put(players[1], "Forest", ZoneNames::GRAVE);
    }
    for (int i = 0; i < 6; ++i) {
        put(players[0], "Forest", ZoneNames::GRAVE);
    }
    EXPECT_TRUE(issues({attackOf(basilisk, 0, 1)}).isEmpty()) << "six cards; an opponent's seven don't count";
    put(players[0], "Forest", ZoneNames::GRAVE);
    EXPECT_EQ(mentions(issues({attackOf(basilisk, 0, 1)}), "must block"), 1);
}

TEST_F(CombatRulesRestTest, BlockingCostIsAskedOncePerCreatureAndNeverRefusesTheBlock)
{
    startGame();
    Server_Card *attacker = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *other = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *blocker = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *free = put(players[2], "Test Bear", ZoneNames::TABLE);
    Server_Card *rays = put(players[2], "Test Rays", ZoneNames::TABLE);
    attach(players[2], rays, blocker);
    const CombatAttack a = blockedBy(attackOf(attacker, 0, 1), 1, {blocker});
    const CombatAttack b = blockedBy(attackOf(other, 0, 1), 1, {blocker});
    EXPECT_EQ(mentions(issues({a}), "pay {3} to block with Test Bear (Test Rays)"), 1);
    EXPECT_EQ(mentions(issues({a, b}), "to block with"), 1) << "one creature, one payment";
    EXPECT_EQ(verdict(a, attacker, blocker), BlockVerdict::Legal);
    EXPECT_TRUE(issues({blockedBy(attackOf(attacker, 0, 2), 2, {free})}).isEmpty());
    move(players[2], rays, ZoneNames::GRAVE);
    EXPECT_TRUE(issues({a}).isEmpty());
}

TEST_F(CombatRulesRestTest, NobodyHasToPayToObeyARequirement)
{
    startGame();
    Server_Card *attacker = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *taxed = put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[2], "Test Bear", ZoneNames::TABLE);
    attach(players[0], put(players[0], "Test Lure", ZoneNames::TABLE), attacker);
    attach(players[0], put(players[0], "Test Rays", ZoneNames::TABLE), taxed);
    EXPECT_EQ(mentions(issues({attackOf(attacker, 0, 1)}), "must block"), 1) << "only the untaxed bear";
    attach(players[0], put(players[0], "Test Presence", ZoneNames::TABLE), attacker);
    EXPECT_TRUE(issues({attackOf(attacker, 0, 1)}).isEmpty()) << "every block of it costs {3}";
    EXPECT_TRUE(issues({attackOf(attacker, 0, 2)}).isEmpty());
}

TEST_F(CombatRulesRestTest, CostOnTheAttackerOnlyCountsForBlocksOfThatAttacker)
{
    startGame();
    Server_Card *enchanted = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *plain = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *one = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *two = put(players[2], "Test Bear", ZoneNames::TABLE);
    attach(players[0], put(players[0], "Test Presence", ZoneNames::TABLE), enchanted);
    EXPECT_EQ(
        mentions(issues({blockedBy(attackOf(enchanted, 0, 1), 1, {one}), blockedBy(attackOf(plain, 0, 2), 2, {two})}),
                 "to block with"),
        1);
    EXPECT_TRUE(issues({blockedBy(attackOf(plain, 0, 2), 2, {two})}).isEmpty());
}

TEST_F(CombatRulesRestTest, CountedCostFollowsTheCountersAndTheHand)
{
    startGame();
    Server_Card *proto = put(players[1], "Test Prototype", ZoneNames::TABLE);
    Server_Card *attacker = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *held = put(players[2], "Test Bear", ZoneNames::TABLE);
    const CombatAttack blocked = blockedBy(attackOf(attacker, 0, 1), 1, {proto});
    EXPECT_TRUE(issues({blocked}).isEmpty()) << "no counter, nothing to pay";
    EXPECT_TRUE(issues({attackOf(proto, 1, 2)}).isEmpty());
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_SetCardCounter::ext);
    cmd->set_zone(ZoneNames::TABLE);
    cmd->set_card_id(proto->getId());
    cmd->set_counter_type("+1/+1");
    cmd->set_counter_value(2);
    GameEventStorage ges;
    ASSERT_EQ(send(players[1], command, ges), Response::RespOk);
    EXPECT_EQ(mentions(issues({blocked}), "pay {2} to block with"), 1);
    EXPECT_EQ(mentions(issues({attackOf(proto, 1, 2)}), "pay {2} to attack with"), 1);

    attach(players[0], put(players[0], "Test Cowed", ZoneNames::TABLE), held);
    put(players[0], "Forest", ZoneNames::HAND);
    put(players[0], "Forest", ZoneNames::HAND);
    const int hand = int(zone(players[0], ZoneNames::HAND)->getCards().size());
    ASSERT_GT(hand, 0);
    EXPECT_EQ(mentions(issues({blockedBy(attackOf(attacker, 0, 2), 2, {held})}),
                       QStringLiteral("pay {%1} to block with").arg(hand)),
              1)
        << "the Aura controller's hand";
}

TEST_F(CombatRulesRestTest, OnlyOneCreatureCanBlockOverAllPlayers)
{
    startGame();
    Server_Card *arbiter = put(players[2], "Test Arbiter", ZoneNames::TABLE);
    arbiter->setTapped(true);
    Server_Card *first = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *second = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *one = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *two = put(players[2], "Test Bear", ZoneNames::TABLE);
    const CombatAttack a = blockedBy(attackOf(first, 0, 1), 1, {one});
    const CombatAttack b = blockedBy(attackOf(second, 0, 2), 2, {two});
    EXPECT_TRUE(issues({a, attackOf(second, 0, 2)}).isEmpty());
    EXPECT_EQ(mentions(issues({a, b}), "no more than 1"), 1);
    // The one place is taken, so the lured attacker on the other player needs no blocker.
    attach(players[0], put(players[0], "Test Lure", ZoneNames::TABLE), second);
    EXPECT_EQ(mentions(issues({attackOf(second, 0, 2)}), "must block"), 1);
    EXPECT_TRUE(issues({a, attackOf(second, 0, 2)}).isEmpty());
    move(players[2], arbiter, ZoneNames::GRAVE);
    EXPECT_TRUE(issues({a, b}).isEmpty());
    EXPECT_EQ(mentions(issues({a, attackOf(second, 0, 2)}), "must block"), 1);
}

TEST_F(CombatRulesRestTest, AMenacingAttackerCannotBeBlockedWhenOnlyOneMayBlock)
{
    startGame();
    Server_Card *ogre = put(players[0], "Test Ogre", ZoneNames::TABLE);
    put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Bear", ZoneNames::TABLE);
    attach(players[0], put(players[0], "Test Lure", ZoneNames::TABLE), ogre);
    EXPECT_EQ(mentions(issues({attackOf(ogre, 0, 1)}), "must block"), 2);
    put(players[2], "Test Arbiter", ZoneNames::TABLE);
    EXPECT_TRUE(issues({attackOf(ogre, 0, 1)}).isEmpty());
}

TEST_F(CombatRulesRestTest, AttackingGateIsReadFromTheRealCombat)
{
    startGame();
    Server_Card *tithes = put(players[0], "Test Tithes", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *blocker = put(players[1], "Test Bear", ZoneNames::TABLE);
    const CombatAttack blocked = blockedBy(attackOf(bear, 0, 1), 1, {blocker});
    EXPECT_TRUE(issues({blocked}).isEmpty()) << "it isn't attacking";
    tithes->setAttacking(true);
    EXPECT_EQ(mentions(issues({blocked}), "pay {1} to block with"), 1);
}

} // namespace
