/** @file pump_cant_attack_or_block_test.cpp
 *  @brief Pump `KW$ HIDDEN CARDNAME can't attack or block.`: one text, two until-end-of-turn keywords; an attack by
 *         the creature is advised against and a goad requirement excuses it. Made-up cards.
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
    {"off", "Name:Test Off Balance\nManaCost:W\nTypes:Instant\n"
            "A:SP$ Pump | ValidTgts$ Creature | KW$ HIDDEN CARDNAME can't attack or block. | IsCurse$ True\n"},
    {"horn", "Name:Test Horn\nManaCost:1 R\nTypes:Instant\nA:SP$ Goad | ValidTgts$ Creature\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"bird", "Name:Test Bird\nManaCost:1 U\nTypes:Creature Bird\nPT:1/1\nK:Flying\n"},
    {"ogre", "Name:Test Ogre\nManaCost:2 R\nTypes:Creature Ogre\nPT:3/1\nK:Menace\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 3; ++i) {
        for (const char *name : {"Test Off Balance", "Test Horn", "Test Bird", "Test Ogre"}) {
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

class PumpCantAttackOrBlockTest : public ::testing::Test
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
                if (qstrcmp(toZone, ZoneNames::TABLE) == 0) {
                    moved->setSummoningSick(
                        false); // a test's permanent counts as having been there since the turn began
                }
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

TEST_F(PumpCantAttackOrBlockTest, KeywordsLapseAndUndoRemovesThem)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(cast(players[0], "Test Off Balance", bear, ges), Response::RespOk);
    ASSERT_TRUE(resolved(ges));
    const QStringList kws = game->eotKeywordsOf(0, bear->getId());
    EXPECT_TRUE(kws.contains(QString::fromLatin1(rules::kPumpCantBlock)));
    EXPECT_TRUE(kws.contains(QString::fromLatin1(rules::kPumpCantAttack)));
    GameEventStorage undoGes;
    ASSERT_EQ(undo(players[0], undoGes), Response::RespOk);
    EXPECT_TRUE(game->eotKeywordsOf(0, bear->getId()).isEmpty());
    castOk("Test Off Balance", bear);
    game->setActivePlayer(1);
    EXPECT_TRUE(game->eotKeywordsOf(0, bear->getId()).isEmpty());
}

TEST_F(PumpCantAttackOrBlockTest, AttackIsAdvisedAgainst)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *other = put(players[0], "Test Bear", ZoneNames::TABLE);
    EXPECT_EQ(mentions(issues({attackOf(bear, 0, 1), attackOf(other, 0, 1)}), "can't attack"), 0);
    castOk("Test Off Balance", bear);
    EXPECT_EQ(mentions(issues({attackOf(bear, 0, 1), attackOf(other, 0, 1)}), "can't attack"), 1);
    EXPECT_EQ(mentions(issues({attackOf(other, 0, 1)}), "can't attack"), 0);
}

TEST_F(PumpCantAttackOrBlockTest, GoadedCreatureThatCantAttackIsNotDemandedToAttack)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *other = put(players[0], "Test Bear", ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(cast(players[1], "Test Horn", bear, ges), Response::RespOk);
    ASSERT_TRUE(resolved(ges));
    EXPECT_EQ(mentions(issues({attackOf(other, 0, 1)}), "is goaded and must attack"), 1);
    castOk("Test Off Balance", bear);
    EXPECT_EQ(mentions(issues({attackOf(other, 0, 1)}), "is goaded and must attack"), 0);
}

TEST_F(PumpCantAttackOrBlockTest, BlockIsRefusedAndUndoAllowsItAgain)
{
    startGame();
    Server_Card *ogre = put(players[0], "Test Ogre", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    castOk("Test Off Balance", bear);
    game->setActivePhase(5);
    Command_DeclareAttacker attackCmd;
    attackCmd.set_card_id(ogre->getId());
    attackCmd.set_defender_player_id(1);
    attackCmd.set_defender_card_id(-1);
    GameEventStorage attackGes;
    ASSERT_EQ(players[0]->cmdDeclareAttacker(attackCmd, rc, attackGes), Response::RespOk);
    Command_ConfirmCombat confirm;
    confirm.set_step(Command_ConfirmCombat::ATTACKERS);
    GameEventStorage confirmGes;
    ASSERT_EQ(players[0]->cmdConfirmCombat(confirm, rc, confirmGes), Response::RespOk);
    game->setActivePhase(6);
    Command_DeclareBlocker block;
    block.set_card_id(bear->getId());
    block.set_attacker_player_id(0);
    block.set_attacker_card_id(ogre->getId());
    GameEventStorage refused;
    EXPECT_NE(players[1]->cmdDeclareBlocker(block, rc, refused), Response::RespOk);
    GameEventStorage undoGes;
    ASSERT_EQ(undo(players[0], undoGes), Response::RespOk);
    GameEventStorage allowed;
    EXPECT_EQ(players[1]->cmdDeclareBlocker(block, rc, allowed), Response::RespOk);
}

} // namespace
