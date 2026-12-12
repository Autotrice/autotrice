/** @file pump_must_be_blocked_test.cpp
 *  @brief Tests for the Pump keywords `HIDDEN CARDNAME must be blocked if able.` and `HIDDEN All creatures able to
 *         block CARDNAME do so.`: the token is a until-end-of-turn keyword and combat restrictions advise (never
 *         block the command) when the requirement is broken. Made-up cards.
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

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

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
    {"lure", "Name:Test Lure\nManaCost:G\nTypes:Instant\n"
             "A:SP$ Pump | ValidTgts$ Creature | KW$ HIDDEN CARDNAME must be blocked if able.\n"},
    {"call", "Name:Test Call\nManaCost:G\nTypes:Sorcery\n"
             "A:SP$ PumpAll | ValidCards$ Creature.YouCtrl | KW$ HIDDEN All creatures able to block CARDNAME do so.\n"},
    {"muzzle", "Name:Test Muzzle\nManaCost:G\nTypes:Instant\n"
               "A:SP$ Pump | ValidTgts$ Creature | KW$ HIDDEN CARDNAME can't block.\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"bird", "Name:Test Bird\nManaCost:1 U\nTypes:Creature Bird\nPT:1/1\nK:Flying\n"},
    {"ogre", "Name:Test Ogre\nManaCost:2 R\nTypes:Creature Ogre\nPT:3/1\nK:Menace\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 3; ++i) {
        for (const char *name : {"Test Lure", "Test Call", "Test Muzzle", "Test Bird", "Test Ogre"}) {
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

class PumpMustBeBlockedTest : public ::testing::Test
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
                          .commanderRules = false,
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
};

TEST_F(PumpMustBeBlockedTest, SupportedTextsAreAcceptedAndOtherHiddenTextsStayRefused)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse(
                                     "SP$ Pump | ValidTgts$ Creature | KW$ HIDDEN CARDNAME must be blocked if able."))
                    .isEmpty());
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("SP$ PumpAll | ValidCards$ Creature.YouCtrl | KW$ HIDDEN All "
                                                      "creatures able to block CARDNAME do so."))
                    .isEmpty());
    EXPECT_FALSE(
        checkAbilityLink(
            ScriptAbility::parse("SP$ Pump | ValidTgts$ Creature | KW$ HIDDEN CARDNAME attacks each combat if able."))
            .isEmpty());
}

TEST_F(PumpMustBeBlockedTest, TokenIsAnEndOfTurnKeywordThatLapses)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    castOk("Test Lure", bear);
    EXPECT_TRUE(game->eotKeywordsOf(0, bear->getId()).contains(QString::fromLatin1(rules::kPumpMustBeBlocked)));
    game->setActivePlayer(1);
    EXPECT_TRUE(game->eotKeywordsOf(0, bear->getId()).isEmpty());
}

TEST_F(PumpMustBeBlockedTest, MustBeBlockedIsFlaggedUntilOneAbleBlockerBlocks)
{
    startGame();
    Server_Card *attacker = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *blocker = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *other = put(players[1], "Test Bear", ZoneNames::TABLE);
    EXPECT_TRUE(issues({attackOf(attacker, 0, 1)}).isEmpty()) << "no requirement yet";
    castOk("Test Lure", attacker);
    EXPECT_EQ(mentions(issues({attackOf(attacker, 0, 1)}), "must be blocked if able"), 1);
    CombatAttack blocked = attackOf(attacker, 0, 1);
    blocked.blockers.append({1, blocker->getId()});
    EXPECT_TRUE(issues({blocked}).isEmpty()) << "one blocker satisfies it; the other need not block";
    blocker->setTapped(true);
    EXPECT_EQ(mentions(issues({attackOf(attacker, 0, 1)}), "must be blocked if able"), 1) << "the other bear is able";
    other->setTapped(true);
    EXPECT_TRUE(issues({attackOf(attacker, 0, 1)}).isEmpty()) << "no untapped blocker";
}

TEST_F(PumpMustBeBlockedTest, FlyingMenaceAndCantBlockLimitWhoIsAble)
{
    startGame();
    Server_Card *bird = put(players[0], "Test Bird", ZoneNames::TABLE);
    Server_Card *ogre = put(players[0], "Test Ogre", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    castOk("Test Lure", bird);
    castOk("Test Lure", ogre);
    EXPECT_TRUE(issues({attackOf(bird, 0, 1)}).isEmpty()) << "a bear can't block a flyer";
    Server_Card *ownBird = put(players[1], "Test Bird", ZoneNames::TABLE);
    EXPECT_EQ(mentions(issues({attackOf(bird, 0, 1)}), "must be blocked"), 1) << "a flyer can";
    ownBird->setTapped(true);
    EXPECT_TRUE(issues({attackOf(bird, 0, 1)}).isEmpty());
    ownBird->setTapped(false);

    // Menace: the lone bear can't block it alone; with a partner the requirement stands.
    ownBird->setTapped(true);
    EXPECT_TRUE(issues({attackOf(ogre, 0, 1)}).isEmpty()) << "menace needs two blockers";
    ownBird->setTapped(false);
    EXPECT_EQ(mentions(issues({attackOf(ogre, 0, 1)}), "must be blocked"), 1) << "the bird is a partner";

    // A creature that can't block this turn is not able.
    castOk("Test Muzzle", bear);
    castOk("Test Muzzle", ownBird);
    EXPECT_TRUE(issues({attackOf(ogre, 0, 1)}).isEmpty());
    EXPECT_TRUE(issues({attackOf(bird, 0, 1)}).isEmpty());
}

TEST_F(PumpMustBeBlockedTest, ABlockerOnAnotherRequiredAttackerIsExcused)
{
    startGame();
    Server_Card *first = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *second = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *plain = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *blocker = put(players[1], "Test Bear", ZoneNames::TABLE);
    castOk("Test Lure", first);
    castOk("Test Lure", second);
    CombatAttack a = attackOf(first, 0, 1);
    a.blockers.append({1, blocker->getId()});
    EXPECT_TRUE(issues({a, attackOf(second, 0, 1)}).isEmpty())
        << "the only blocker is committed to a required attacker";
    CombatAttack onPlain = attackOf(plain, 0, 1);
    onPlain.blockers.append({1, blocker->getId()});
    EXPECT_EQ(mentions(issues({onPlain, attackOf(second, 0, 1)}), "second"), 0);
    EXPECT_EQ(mentions(issues({onPlain, attackOf(second, 0, 1)}), "must be blocked if able"), 1)
        << "blocking an attacker without the requirement doesn't excuse it";
}

TEST_F(PumpMustBeBlockedTest, AllAbleCreaturesMustBlockFlagsEachIdleOne)
{
    startGame();
    Server_Card *attacker = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *one = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *two = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *three = put(players[1], "Test Bear", ZoneNames::TABLE);
    castOk("Test Call", nullptr);
    EXPECT_EQ(mentions(issues({attackOf(attacker, 0, 1)}), "must block"), 3);
    CombatAttack attack = attackOf(attacker, 0, 1);
    attack.blockers.append({1, one->getId()});
    EXPECT_EQ(mentions(issues({attack}), "must block"), 2);
    three->setTapped(true);
    EXPECT_EQ(mentions(issues({attack}), "must block"), 1) << "a tapped creature isn't able";
    attack.blockers.append({1, two->getId()});
    EXPECT_TRUE(issues({attack}).isEmpty());
}

TEST_F(PumpMustBeBlockedTest, AllAbleCreaturesExcuseOnesCommittedToAnotherRequiredAttacker)
{
    startGame();
    Server_Card *a1 = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *a2 = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *b1 = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *b2 = put(players[1], "Test Bear", ZoneNames::TABLE);
    castOk("Test Call", nullptr);
    CombatAttack x = attackOf(a1, 0, 1);
    CombatAttack y = attackOf(a2, 0, 1);
    x.blockers.append({1, b1->getId()});
    y.blockers.append({1, b2->getId()});
    EXPECT_TRUE(issues({x, y}).isEmpty()) << "each blocker is legally busy with the other attacker";
    y.blockers.clear();
    const QStringList flagged = issues({x, y});
    EXPECT_EQ(mentions(flagged, "must block"), 2) << "idle b2 owes a block to each attacker; b1 is excused for a2";
}

TEST_F(PumpMustBeBlockedTest, AutomationOffRaisesNothing)
{
    startGame(false);
    Server_Card *attacker = put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Bear", ZoneNames::TABLE);
    EXPECT_TRUE(issues({attackOf(attacker, 0, 1)}).isEmpty());
}

} // namespace
