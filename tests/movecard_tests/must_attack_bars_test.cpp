/** @file must_attack_bars_test.cpp
 *  @brief A creature that cannot attack, or could attack only by paying a cost, gets no "must attack if able" advice
 *         (MustAttack static and goad; CR 508.1d). Has its own scripts and deck; made-up cards in Forge syntax.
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

#include <QList>
#include <QMap>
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
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_combat_damage_plan.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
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
    {"aura", "Name:Test Goad Aura\nManaCost:1 R\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
             "S:Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | Goad$ True\n"},
    {"rage", "Name:Test Rage\nManaCost:1 R\nTypes:Enchantment\nS:Mode$ MustAttack | ValidCreature$ Creature.YouCtrl\n"},
    {"moat", "Name:Test Moat\nManaCost:2 W\nTypes:Enchantment\nS:Mode$ CantAttack | ValidCard$ Creature.OppCtrl\n"},
    {"tax", "Name:Test Tax\nManaCost:1 W\nTypes:Enchantment\n"
            "S:Mode$ CantAttackUnless | ValidCard$ Creature.OppCtrl | Cost$ 2\n"},
    {"ward", "Name:Test Ward\nManaCost:1 W\nTypes:Enchantment\n"
             "S:Mode$ CantAttack | ValidCard$ Creature.OppCtrl | Target$ You\n"},
    {"prison", "Name:Test Prison\nManaCost:2 W\nTypes:Enchantment\n"
               "S:Mode$ CantAttackUnless | ValidCard$ Creature.OppCtrl | Target$ You | Cost$ 2\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Goad Aura", "Test Rage", "Test Moat", "Test Tax", "Test Ward", "Test Prison",
                             "Test Bear", "Test Bear"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class MustAttackBarsTest : public ::testing::Test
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
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the library to @p to (a zone name) outside any command.
    static Server_Card *place(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::DECK, ZoneNames::HAND}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int index = 0; index < cards.size(); ++index) {
                if (cards[index]->getName() != name || qstrcmp(from, to) == 0) {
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

    Response::ResponseCode resolve(Server_Card *spell)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(spell->getId());
        GameEventStorage ges;
        return players[0]->cmdResolveCard(cmd, rc, ges);
    }

    Response::ResponseCode undo()
    {
        Command_UndoResolve cmd;
        GameEventStorage ges;
        const Response::ResponseCode response = players[0]->cmdUndoResolve(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }
};

/// Attaches @p aura (on the battlefield) to @p target.
void attach(Server_Player *player, Server_Card *aura, Server_Card *target)
{
    Command_AttachCard cmd;
    cmd.set_start_zone(ZoneNames::TABLE);
    cmd.set_card_id(aura->getId());
    cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
    cmd.set_target_zone(ZoneNames::TABLE);
    cmd.set_target_card_id(target->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(player->cmdAttachCard(cmd, rc, ges), Response::RespOk);
}

/// The combat issues for a declaration in which @p attacker (controlled by player 1) attacks @p defender, or, with
/// @p defender < 0, in which nothing attacks but a bystander does.
QString issuesOf(Server_Game *game,
                 const rules::CardScriptLibrary &library,
                 Server_Card *attacker,
                 Server_Card *bystander,
                 int defender)
{
    CombatAttack attack;
    attack.attackerPlayerId = 1;
    attack.attackerCardId = defender < 0 ? bystander->getId() : attacker->getId();
    attack.defenderPlayerId = defender < 0 ? 2 : defender;
    QStringList result;
    for (const CombatIssue &issue : combatRestrictionIssues(game, library, {attack}, false)) {
        result.append(issue.reason);
    }
    return result.join("|");
}

/// Whether the combat issues for a declaration in which only @p other (also player 1's) attacks @p otherDefender
/// say that @p bear must attack (a MustAttack static or a goad), and whether they name a goader it must avoid.
QStringList reasonsFor(Server_Game *game,
                       const rules::CardScriptLibrary &library,
                       Server_Card *bear,
                       Server_Card *other,
                       int otherDefender)
{
    CombatAttack attack;
    attack.attackerPlayerId = 1;
    attack.attackerCardId = other->getId();
    attack.defenderPlayerId = otherDefender;
    QStringList result;
    for (const CombatIssue &issue : combatRestrictionIssues(game, library, {attack}, false)) {
        if (issue.playerId == 1 && issue.cardId == bear->getId()) {
            result.append(issue.reason);
        }
    }
    return result;
}

bool mustAttack(const QStringList &reasons)
{
    for (const QString &reason : reasons) {
        if (reason.contains("must attack if able")) {
            return true;
        }
    }
    return false;
}

class MustAttackFixture : public MustAttackBarsTest
{
protected:
    Server_Card *bear = nullptr;
    Server_Card *other = nullptr;

    void setUpBoard(bool goad)
    {
        startGame();
        bear = place(players[1], "Test Bear", ZoneNames::TABLE);
        other = place(players[1], "Test Bear", ZoneNames::TABLE);
        if (goad) {
            Server_Card *aura = place(players[0], "Test Goad Aura", ZoneNames::TABLE);
            attach(players[0], aura, bear);
        } else {
            place(players[1], "Test Rage", ZoneNames::TABLE);
        }
        game->setActivePlayer(1);
    }
    bool flagged()
    {
        return mustAttack(reasonsFor(game, server.library, bear, other, 2));
    }
};

TEST_F(MustAttackFixture, PlainMustAttackIsStillFlagged)
{
    setUpBoard(false);
    EXPECT_TRUE(flagged());
}

TEST_F(MustAttackFixture, MustAttackIgnoresACreatureThatCantAttack)
{
    setUpBoard(false);
    place(players[0], "Test Moat", ZoneNames::TABLE);
    EXPECT_FALSE(flagged()) << "a static CantAttack bars it from every defender";
}

TEST_F(MustAttackFixture, MustAttackIgnoresACreatureThatCouldOnlyAttackByPaying)
{
    setUpBoard(false);
    place(players[0], "Test Tax", ZoneNames::TABLE);
    EXPECT_FALSE(flagged()) << "nobody has to pay a cost to attack (CR 508.1d)";
}

TEST_F(MustAttackFixture, MustAttackStaysWhenOnlyOneDefenderIsBarredOrTaxed)
{
    setUpBoard(false);
    place(players[0], "Test Ward", ZoneNames::TABLE); // can't attack player 0, player 2 is open
    EXPECT_TRUE(flagged());
    place(players[2], "Test Ward", ZoneNames::TABLE);
    EXPECT_FALSE(flagged()) << "both defenders barred";
}

TEST_F(MustAttackFixture, MustAttackStaysWhenOnlyOneDefenderCostsMana)
{
    setUpBoard(false);
    place(players[0], "Test Prison", ZoneNames::TABLE);
    EXPECT_TRUE(flagged());
    place(players[2], "Test Prison", ZoneNames::TABLE);
    EXPECT_FALSE(flagged()) << "every defender costs mana";
}

TEST_F(MustAttackFixture, PlainGoadIsStillFlagged)
{
    setUpBoard(true);
    EXPECT_TRUE(flagged());
}

TEST_F(MustAttackFixture, GoadIgnoresACreatureThatCantAttack)
{
    setUpBoard(true);
    place(players[0], "Test Moat", ZoneNames::TABLE);
    EXPECT_FALSE(flagged());
}

TEST_F(MustAttackFixture, GoadIgnoresACreatureThatCouldOnlyAttackByPaying)
{
    setUpBoard(true);
    place(players[0], "Test Tax", ZoneNames::TABLE);
    EXPECT_FALSE(flagged());
}

TEST_F(MustAttackFixture, GoadStaysWhenOnlyOneDefenderIsBarredOrCostsMana)
{
    setUpBoard(true);
    place(players[2], "Test Ward", ZoneNames::TABLE);
    EXPECT_TRUE(flagged()) << "the goader can still be attacked for free";
    place(players[0], "Test Prison", ZoneNames::TABLE);
    EXPECT_FALSE(flagged()) << "both defenders barred or taxed";
}

TEST_F(MustAttackFixture, GoadedAttackOnTheGoaderNeedsNoOtherTargetWhenTheOthersAreBarred)
{
    setUpBoard(true);
    // The goaded bear attacks its goader (player 0).
    CombatAttack attack;
    attack.attackerPlayerId = 1;
    attack.attackerCardId = bear->getId();
    attack.defenderPlayerId = 0;
    const auto text = [&]() {
        QStringList result;
        for (const CombatIssue &issue : combatRestrictionIssues(game, server.library, {attack}, false)) {
            if (issue.cardId == bear->getId()) {
                result.append(issue.reason);
            }
        }
        return result.join("|");
    };
    EXPECT_TRUE(text().contains("other than its goader"));
    place(players[2], "Test Ward", ZoneNames::TABLE);
    EXPECT_FALSE(text().contains("other than its goader"));
}

} // namespace
