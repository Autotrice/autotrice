/** @file pump_keywords_test.cpp
 *  @brief Pump / PumpAll `KW$` grants of Landwalk:<basic type>, Infect, Wither and Toxic:N: the support check, and
 *         that combat reads the until-end-of-turn grant like the printed keyword. Made-up cards.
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
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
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
// The global RNG_Abstract *rng these tests set is defined once in movecard_rng.cpp (grouped target).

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
    {"venom", "Name:Test Venom\nManaCost:G\nTypes:Instant\nA:SP$ Pump | ValidTgts$ Creature | KW$ Infect\n"},
    {"sting", "Name:Test Sting\nManaCost:G\nTypes:Instant\nA:SP$ Pump | ValidTgts$ Creature | KW$ Toxic:1\n"},
    {"walk", "Name:Test Walk\nManaCost:G\nTypes:Instant\nA:SP$ Pump | ValidTgts$ Creature | KW$ Landwalk:Forest\n"},
    {"rot", "Name:Test Rot\nManaCost:G\nTypes:Instant\nA:SP$ Pump | ValidTgts$ Creature | KW$ Wither\n"},
    {"ward", "Name:Test Ward\nManaCost:G\nTypes:Instant\n"
             "A:SP$ Pump | ValidTgts$ Creature | KW$ Prevent all damage that would be dealt by CARDNAME.\n"},
    {"cward", "Name:Test Combat Ward\nManaCost:G\nTypes:Instant\n"
              "A:SP$ Pump | ValidTgts$ Creature | KW$ Prevent all combat damage that would be dealt by CARDNAME.\n"},
    {"shield", "Name:Test Shield\nManaCost:G\nTypes:Instant\n"
               "A:SP$ Pump | ValidTgts$ Creature | KW$ Prevent all damage that would be dealt to CARDNAME.\n"},
    {"aegis", "Name:Test Aegis\nManaCost:G\nTypes:Instant\n"
              "A:SP$ Pump | ValidTgts$ Creature | KW$ Protection from green\n"},
    {"band", "Name:Test Band\nManaCost:G\nTypes:Instant\nA:SP$ Pump | ValidTgts$ Creature | KW$ Banding\n"},
    {"wall", "Name:Test Wall\nManaCost:1 W\nTypes:Creature Wall\nPT:0/5\n"},
    {"guard", "Name:Test Guard\nManaCost:1 W\nTypes:Creature Soldier\nPT:1/4\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 3; ++i) {
        for (const char *name : {"Test Venom", "Test Sting", "Test Rot", "Test Walk", "Test Shield", "Test Ward",
                                 "Test Combat Ward", "Test Aegis", "Test Band"}) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Bear", "main");
        deck.addCard("Test Wall", "main");
        deck.addCard("Test Guard", "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class PumpKeywordsTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};
    ResponseContainer rc{0};
    bool commanderRules = false;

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

    void startGame(bool automate = true)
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
                          .automateCardEffects = automate};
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

    /// Declares @p card against player 1, confirms the attackers and moves to declare blockers; player 1 blocks
    /// nothing.
    void attack(Server_Card *card)
    {
        game->setActivePhase(5);
        GameEventStorage ges;
        Command_DeclareAttacker cmd;
        cmd.set_card_id(card->getId());
        cmd.set_defender_player_id(1);
        cmd.set_defender_card_id(-1);
        ASSERT_EQ(players[0]->cmdDeclareAttacker(cmd, rc, ges), Response::RespOk);
        Command_ConfirmCombat confirm;
        confirm.set_step(Command_ConfirmCombat::ATTACKERS);
        ASSERT_EQ(players[0]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
        game->setActivePhase(6);
        Command_ConfirmCombat blocks;
        blocks.set_step(Command_ConfirmCombat::BLOCKERS);
        ASSERT_EQ(players[1]->cmdConfirmCombat(blocks, rc, ges), Response::RespOk);
    }

    /// A bear attacks and a wall blocks it, optionally after "Test Shield" went on the wall; the wall's damage after
    /// combat damage (-1 when the command refused).
    int wallDamageAfterBlockedAttack(bool shield)
    {
        Server_Card *attacker = put(players[0], "Test Bear", ZoneNames::TABLE);
        Server_Card *wall = put(players[1], "Test Wall", ZoneNames::TABLE);
        if (shield) {
            castOk("Test Shield", wall);
        }
        game->setActivePhase(5);
        GameEventStorage a;
        Command_DeclareAttacker declare;
        declare.set_card_id(attacker->getId());
        declare.set_defender_player_id(1);
        declare.set_defender_card_id(-1);
        EXPECT_EQ(players[0]->cmdDeclareAttacker(declare, rc, a), Response::RespOk);
        Command_ConfirmCombat attackers;
        attackers.set_step(Command_ConfirmCombat::ATTACKERS);
        EXPECT_EQ(players[0]->cmdConfirmCombat(attackers, rc, a), Response::RespOk);
        game->setActivePhase(6);
        Command_DeclareBlocker block;
        block.set_card_id(wall->getId());
        block.set_attacker_player_id(0);
        block.set_attacker_card_id(attacker->getId());
        EXPECT_EQ(players[1]->cmdDeclareBlocker(block, rc, a), Response::RespOk);
        Command_ConfirmCombat blocks;
        blocks.set_step(Command_ConfirmCombat::BLOCKERS);
        EXPECT_EQ(players[1]->cmdConfirmCombat(blocks, rc, a), Response::RespOk);
        GameEventStorage ges;
        if (players[0]->cmdDealCombatDamage(Command_DealCombatDamage(), rc, ges) != Response::RespOk) {
            return -1;
        }
        return wall->getDamage();
    }
};

QStringList kwReasons(const char *kw)
{
    return rules::checkAbilityLink(
        rules::ScriptAbility::parse(QStringLiteral("SP$ Pump | ValidTgts$ Creature | KW$ ") + QString::fromLatin1(kw)));
}

TEST_F(PumpKeywordsTest, SupportCheckAcceptsTheCombatKeywordsAndKeepsTheParameter)
{
    for (const char *kw :
         {"Landwalk:Forest", "Landwalk:Island", "Landwalk:Swamp", "Landwalk:Mountain", "Landwalk:Plains",
          "Landwalk:Snow", "Landwalk:Legendary", "Infect", "Wither", "Toxic:1", "Toxic:2", "Flying & Infect"}) {
        EXPECT_TRUE(kwReasons(kw).isEmpty()) << kw;
    }
    EXPECT_EQ(rules::pumpKeywords(QStringLiteral("Toxic:1")), QStringList{QStringLiteral("Toxic:1")});
    EXPECT_EQ(rules::pumpKeywords(QStringLiteral("Landwalk:Forest & Infect")),
              (QStringList{QStringLiteral("Landwalk:Forest"), QStringLiteral("Infect")}));
    EXPECT_TRUE(rules::checkAbilityLink(
                    rules::ScriptAbility::parse("SP$ PumpAll | ValidCards$ Creature.YouCtrl | KW$ Landwalk:Forest"))
                    .isEmpty());
}

TEST_F(PumpKeywordsTest, SupportCheckRefusesWhatCombatDoesNotUnderstand)
{
    for (const char *kw : {"Landwalk:", "Toxic", "Toxic:x", "Toxic:0", "Toxic:-1", "Infect:1",
                           "Protection from everything", "Protection from red and from blue"}) {
        EXPECT_FALSE(kwReasons(kw).isEmpty()) << kw;
    }
}

TEST_F(PumpKeywordsTest, SupportCheckAcceptsGrantedPersistUndyingMyriad)
{
    // S4a: shown on the card like the static grants; their triggers stay manual.
    for (const char *kw : {"Persist", "Undying", "Myriad", "Flying & Persist"}) {
        EXPECT_TRUE(kwReasons(kw).isEmpty()) << kw;
    }
}

TEST_F(PumpKeywordsTest, SupportCheckAcceptsPreventionColourProtectionAndBanding)
{
    for (const char *kw :
         {"Banding", "Protection from red", "Protection from white", "Protection from blue", "Protection from black",
          "Protection from green", "Flying & Protection from red",
          "Prevent all damage that would be dealt to CARDNAME.", "Prevent all damage that would be dealt by CARDNAME.",
          "Prevent all damage that would be dealt to and dealt by CARDNAME.",
          "Prevent all combat damage that would be dealt to CARDNAME.",
          "Prevent all combat damage that would be dealt by CARDNAME.",
          "Prevent all combat damage that would be dealt to and dealt by CARDNAME."}) {
        EXPECT_TRUE(kwReasons(kw).isEmpty()) << kw;
    }
    EXPECT_FALSE(kwReasons("Prevent all damage that would be dealt to you.").isEmpty());
}

TEST_F(PumpKeywordsTest, PreventDamageDealtByGrantStopsTheCreaturesCombatDamage)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    bear->setPT("2/2");
    castOk("Test Ward", bear);
    attack(bear);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdDealCombatDamage(Command_DealCombatDamage(), rc, ges), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
}

TEST_F(PumpKeywordsTest, CombatOnlyPreventionStopsCombatDamageAndUndoRestoresIt)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    bear->setPT("2/2");
    GameEventStorage cast1;
    Server_Card *spell = nullptr;
    ASSERT_EQ(cast(players[0], "Test Combat Ward", bear, cast1, &spell), Response::RespOk);
    ASSERT_TRUE(resolved(cast1));
    EXPECT_FALSE(game->eotKeywordsOf(0, bear->getId()).isEmpty());
    GameEventStorage undone;
    ASSERT_EQ(undo(players[0], undone), Response::RespOk);
    EXPECT_TRUE(game->eotKeywordsOf(0, bear->getId()).isEmpty());
    attack(bear);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdDealCombatDamage(Command_DealCombatDamage(), rc, ges), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 38) << "after undo the damage is dealt";
}

TEST_F(PumpKeywordsTest, WithoutThePreventionGrantTheBlockerTakesTheDamage)
{
    startGame();
    EXPECT_EQ(wallDamageAfterBlockedAttack(false), 2);
}

TEST_F(PumpKeywordsTest, PreventDamageDealtToGrantProtectsTheBlocker)
{
    startGame();
    EXPECT_EQ(wallDamageAfterBlockedAttack(true), 0);
}

TEST_F(PumpKeywordsTest, ProtectionFromAColourGrantIsJudgedLikeThePrintedKeyword)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    bear->setPT("2/2");
    castOk("Test Aegis", bear);
    EXPECT_TRUE(game->eotKeywordsOf(0, bear->getId()).contains(QStringLiteral("Protection from green")));
    // Test Bear is green (cost 1 G), so it cannot block a green creature that has the protection.
    Server_Card *blocker = put(players[1], "Test Bear", ZoneNames::TABLE);
    attack(bear);
    GameEventStorage ges;
    Command_ConfirmCombat reopen;
    reopen.set_step(Command_ConfirmCombat::BLOCKERS);
    reopen.set_unconfirm(true);
    ASSERT_EQ(players[1]->cmdConfirmCombat(reopen, rc, ges), Response::RespOk);
    Command_DeclareBlocker cmd;
    cmd.set_card_id(blocker->getId());
    cmd.set_attacker_player_id(0);
    cmd.set_attacker_card_id(bear->getId());
    EXPECT_EQ(players[1]->cmdDeclareBlocker(cmd, rc, ges), Response::RespContextError);
}

TEST_F(PumpKeywordsTest, BandingGrantIsReadByACombatLikeAPrintedOne)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    bear->setPT("2/2");
    Server_Card *blocker = put(players[1], "Test Bear", ZoneNames::TABLE);
    blocker->setPT("2/2");
    castOk("Test Band", bear);
    EXPECT_TRUE(game->eotKeywordsOf(0, bear->getId()).contains(QStringLiteral("Banding")));
    game->setActivePhase(5);
    GameEventStorage a;
    {
        Command_DeclareAttacker cmd;
        cmd.set_card_id(bear->getId());
        cmd.set_defender_player_id(1);
        cmd.set_defender_card_id(-1);
        ASSERT_EQ(players[0]->cmdDeclareAttacker(cmd, rc, a), Response::RespOk);
        Command_ConfirmCombat confirm;
        confirm.set_step(Command_ConfirmCombat::ATTACKERS);
        ASSERT_EQ(players[0]->cmdConfirmCombat(confirm, rc, a), Response::RespOk);
    }
    game->setActivePhase(6);
    {
        Command_DeclareBlocker cmd;
        cmd.set_card_id(blocker->getId());
        cmd.set_attacker_player_id(0);
        cmd.set_attacker_card_id(bear->getId());
        ASSERT_EQ(players[1]->cmdDeclareBlocker(cmd, rc, a), Response::RespOk);
        Command_ConfirmCombat confirm;
        confirm.set_step(Command_ConfirmCombat::BLOCKERS);
        ASSERT_EQ(players[1]->cmdConfirmCombat(confirm, rc, a), Response::RespOk);
    }
    GameEventStorage ges;
    EXPECT_EQ(players[0]->cmdDealCombatDamage(Command_DealCombatDamage(), rc, ges), Response::RespOk);
    EXPECT_EQ(players[1]->getZones().value(ZoneNames::GRAVE)->getCards().size(), 1) << "the blocker took lethal damage";
}

TEST_F(PumpKeywordsTest, InfectGrantGivesPoisonLikeThePrintedKeyword)
{
    commanderRules = true;
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    bear->setPT("2/2");
    castOk("Test Venom", bear);
    EXPECT_TRUE(game->eotKeywordsOf(0, bear->getId()).contains(QStringLiteral("Infect")));
    attack(bear);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdDealCombatDamage(Command_DealCombatDamage(), rc, ges), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    ASSERT_NE(players[1]->getPoisonCounterId(), -1);
    EXPECT_EQ(players[1]->getCounters().value(players[1]->getPoisonCounterId())->getCount(), 2);
}

TEST_F(PumpKeywordsTest, ToxicGrantPoisonsLikeThePrintedKeyword)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    bear->setPT("2/2");
    castOk("Test Sting", bear);
    EXPECT_TRUE(game->eotKeywordsOf(0, bear->getId()).contains(QStringLiteral("Toxic:1")));
    attack(bear);
    GameEventStorage ges;
    // #2317 gave every format a poison counter, so the granted Toxic is dealt like the printed keyword (no longer
    // manual): the damage and one poison counter.
    ASSERT_EQ(players[0]->cmdDealCombatDamage(Command_DealCombatDamage(), rc, ges), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 38);
    ASSERT_NE(players[1]->getPoisonCounterId(), -1);
    EXPECT_EQ(players[1]->getCounters().value(players[1]->getPoisonCounterId())->getCount(), 1);
}

TEST_F(PumpKeywordsTest, WitherGrantIsNeverOrdinaryCreatureDamage)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    bear->setPT("2/2");
    Server_Card *blocker = put(players[1], "Test Guard", ZoneNames::TABLE);
    blocker->setPT("1/4");
    castOk("Test Rot", bear);
    game->setActivePhase(5);
    GameEventStorage a;
    {
        Command_DeclareAttacker cmd;
        cmd.set_card_id(bear->getId());
        cmd.set_defender_player_id(1);
        cmd.set_defender_card_id(-1);
        ASSERT_EQ(players[0]->cmdDeclareAttacker(cmd, rc, a), Response::RespOk);
        Command_ConfirmCombat confirm;
        confirm.set_step(Command_ConfirmCombat::ATTACKERS);
        ASSERT_EQ(players[0]->cmdConfirmCombat(confirm, rc, a), Response::RespOk);
    }
    game->setActivePhase(6);
    {
        Command_DeclareBlocker cmd;
        cmd.set_card_id(blocker->getId());
        cmd.set_attacker_player_id(0);
        cmd.set_attacker_card_id(bear->getId());
        ASSERT_EQ(players[1]->cmdDeclareBlocker(cmd, rc, a), Response::RespOk);
        Command_ConfirmCombat confirm;
        confirm.set_step(Command_ConfirmCombat::BLOCKERS);
        ASSERT_EQ(players[1]->cmdConfirmCombat(confirm, rc, a), Response::RespOk);
    }
    // Since #2908 the server deals it: as -1/-1 counters (CR 120.3d), never as marked damage.
    const auto minusCounters = [](const Server_Card *card) {
        return card->getCounter(card->counterIdForType(QStringLiteral("M1M1")));
    };
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdDealCombatDamage(Command_DealCombatDamage(), rc, ges), Response::RespOk);
    EXPECT_EQ(blocker->getDamage(), 0);
    EXPECT_EQ(minusCounters(blocker), 2);
    EXPECT_EQ(bear->getDamage(), 1) << "the blocker has no wither";
    EXPECT_EQ(minusCounters(bear), 0);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    GameEventStorage undone;
    ASSERT_EQ(undo(players[0], undone), Response::RespOk);
    EXPECT_EQ(minusCounters(blocker), 0);
    EXPECT_EQ(blocker->getDamage(), 0);
    EXPECT_EQ(bear->getDamage(), 0);
}

TEST_F(PumpKeywordsTest, LandwalkGrantIsJudgedLikeThePrintedKeyword)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    bear->setPT("2/2");
    Server_Card *blocker = put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Forest", ZoneNames::TABLE);
    castOk("Test Walk", bear);
    EXPECT_TRUE(game->eotKeywordsOf(0, bear->getId()).contains(QStringLiteral("Landwalk:Forest")));
    attack(bear);
    // ILLEGAL-BLOCKS: the walk is judged, so the block is refused; forced, it is listed.
    GameEventStorage ges;
    Command_ConfirmCombat reopen; // attack() confirmed no blocks
    reopen.set_step(Command_ConfirmCombat::BLOCKERS);
    reopen.set_unconfirm(true);
    ASSERT_EQ(players[1]->cmdConfirmCombat(reopen, rc, ges), Response::RespOk);
    Command_DeclareBlocker cmd;
    cmd.set_card_id(blocker->getId());
    cmd.set_attacker_player_id(0);
    cmd.set_attacker_card_id(bear->getId());
    EXPECT_EQ(players[1]->cmdDeclareBlocker(cmd, rc, ges), Response::RespContextError);
    cmd.set_force(true);
    ASSERT_EQ(players[1]->cmdDeclareBlocker(cmd, rc, ges), Response::RespOk);
    bool flagged = false;
    for (const CombatIssue &issue : game->getCombat().getIssues()) {
        flagged |= issue.reason.contains(QStringLiteral("Landwalk:Forest"));
    }
    EXPECT_TRUE(flagged);
}

} // namespace
