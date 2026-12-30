/** @file t8_733_api_table_single_keys_test.cpp
 *  @brief Single keys on small-table APIs: Goad NoLonger$ (end a goad), and the support side of the other keys.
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
    {"horn", "Name:Test Horn\nManaCost:1 R\nTypes:Instant\nA:SP$ Goad | Defined$ Valid Creature.OppCtrl\n"},
    {"calm", "Name:Test Calm\nManaCost:1 R\nTypes:Instant\n"
             "A:SP$ Goad | NoLonger$ True | Defined$ Valid Creature.OppCtrl\n"},
    {"sleuth",
     "Name:Serene Sleuth\nManaCost:1 W\nTypes:Creature Human Detective\nPT:2/2\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ "
     "TrigInvestigate\nSVar:TrigInvestigate:DB$ Investigate\n"
     "T:Mode$ Phase | Phase$ BeginCombat | ValidPlayer$ You | Execute$ TrigInvestigateEach | TriggerZones$ "
     "Battlefield\n"
     "SVar:TrigInvestigateEach:DB$ Investigate | Num$ Count$Valid Creature.IsGoaded+YouCtrl | SubAbility$ DBNoGoad\n"
     "SVar:DBNoGoad:DB$ Goad | NoLonger$ True | Defined$ Valid Creature.YouCtrl\n"},
    {"aura", "Name:Test Goad Aura\nManaCost:1 R\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
             "S:Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | Goad$ True\n"},
    {"raise", "Name:Test Raise\nManaCost:1 W\nTypes:Sorcery\n"
              "A:SP$ ChangeZone | ValidTgts$ Creature.YouOwn | Origin$ Graveyard | Destination$ Battlefield | "
              "SubAbility$ DBNoGoad\nSVar:DBNoGoad:DB$ Goad | NoLonger$ True | Defined$ Targeted\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Horn", "Test Calm", "Test Bear", "Test Bear", "Serene Sleuth", "Test Goad Aura", "Test Raise"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8733Test : public ::testing::Test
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
        server.library.addTokenScript("c_a_clue_draw", "Name:Clue Token\nManaCost:no cost\nTypes:Artifact Clue\n");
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

    Response::ResponseCode command(Server_Player *player, const GameCommand &cmd)
    {
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode aim(Server_Card *spell, Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(players[0]->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        GameEventStorage ges;
        return players[0]->cmdCreateArrow(cmd, rc, ges);
    }

    /// The goad reports when, of the active player's creatures, only @p bystander attacks.
    int goadIssues(const Server_Card *bystander, int attackerPlayerId) const
    {
        CombatAttack attack;
        attack.attackerPlayerId = attackerPlayerId;
        attack.attackerCardId = bystander->getId();
        attack.defenderPlayerId = players[2]->getPlayerId();
        int count = 0;
        for (const CombatIssue &issue : combatRestrictionIssues(game, server.library, {attack}, false)) {
            count += issue.reason.contains(QStringLiteral("goaded")) ? 1 : 0;
        }
        return count;
    }

    static int clues(Server_Player *player)
    {
        int count = 0;
        for (const Server_Card *card : zone(player, ZoneNames::TABLE)->getCards()) {
            count += card->getName().startsWith(QStringLiteral("Clue")) ? 1 : 0;
        }
        return count;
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

static bool supported(const char *line)
{
    return rules::checkAbilityLink(rules::ScriptAbility::parse(line)).isEmpty();
}

TEST(T8733Support, GoadNoLonger)
{
    EXPECT_TRUE(supported("DB$ Goad | NoLonger$ True | Defined$ Valid Creature.YouCtrl"));
    EXPECT_FALSE(supported("DB$ Goad | NoLonger$ Yes | Defined$ Valid Creature.YouCtrl"));
    EXPECT_FALSE(supported("DB$ Goad | NoLonger$ True | Defined$ Valid Creature.YouCtrl | Duration$ Permanent"));
}

TEST(T8733Support, InvestigateForEachGoadedCreature)
{
    const QMap<QString, QString> svars;
    EXPECT_TRUE(
        rules::checkAbilityLink(
            rules::ScriptAbility::parse("DB$ Investigate | Num$ Count$Valid Creature.IsGoaded+YouCtrl"), false, &svars)
            .isEmpty());
}

TEST(T8733Support, SereneSleuthIsFullySupported)
{
    const rules::CardScript script = rules::CardScript::parse(QStringLiteral(
        "Name:Serene Sleuth\nManaCost:1 W\nTypes:Creature Human Detective\nPT:2/2\n"
        "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ "
        "TrigInvestigate\nSVar:TrigInvestigate:DB$ Investigate\n"
        "T:Mode$ Phase | Phase$ BeginCombat | ValidPlayer$ You | Execute$ TrigInvestigateEach | TriggerZones$ "
        "Battlefield\n"
        "SVar:TrigInvestigateEach:DB$ Investigate | Num$ Count$Valid Creature.IsGoaded+YouCtrl | SubAbility$ "
        "DBNoGoad\nSVar:DBNoGoad:DB$ Goad | NoLonger$ True | Defined$ Valid Creature.YouCtrl\n"));
    const rules::FaceSupport support = rules::checkSupport(script.faces.first());
    for (const rules::AbilitySupport &ability : support.abilities) {
        EXPECT_TRUE(ability.supported) << ability.source.toStdString() << " "
                                       << ability.reasons.join(",").toStdString();
    }
}

TEST_F(T8733Test, NoLongerEndsEveryGoadAndUndoRestoresThem)
{
    startGame();
    place(players[1], "Test Bear", ZoneNames::TABLE);
    place(players[2], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(resolve(place(players[0], "Test Horn", ZoneNames::STACK)), Response::RespOk);
    ASSERT_EQ(game->getEotBuffs().size(), 2);
    const QList<EndOfTurnBuff> goaded = game->getEotBuffs();
    ASSERT_EQ(resolve(place(players[0], "Test Calm", ZoneNames::STACK)), Response::RespOk);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_EQ(game->getEotBuffs().size(), 2);
    for (const EndOfTurnBuff &buff : goaded) {
        EXPECT_TRUE(game->getEotBuffs().contains(buff));
    }
    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST_F(T8733Test, UndoRefusedWhenGoadedPermanentLeftTheBattlefield)
{
    startGame();
    Server_Card *bear = place(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(resolve(place(players[0], "Test Horn", ZoneNames::STACK)), Response::RespOk);
    ASSERT_EQ(resolve(place(players[0], "Test Calm", ZoneNames::STACK)), Response::RespOk);
    ASSERT_TRUE(game->getEotBuffs().isEmpty());
    CardToMove move;
    move.set_card_id(bear->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[1]->moveCard(ges, zone(players[1], ZoneNames::TABLE), {&move}, zone(players[1], ZoneNames::GRAVE),
                                   0, 0),
              Response::RespOk);
    EXPECT_NE(undo(), Response::RespOk);
    EXPECT_TRUE(game->getEotBuffs().isEmpty()) << "no goad may come back for a card that left";
}

TEST_F(T8733Test, SereneSleuthInvestigatesPerGoadedCreatureThenUngoads)
{
    startGame();
    Server_Card *first = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *second = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *sleuth = place(players[0], "Serene Sleuth", ZoneNames::TABLE);
    for (Server_Card *card : {first, second, sleuth}) {
        card->setSummoningSick(false);
    }
    // Two of the three creatures are goaded by effects of player 1.
    for (Server_Card *bear : {first, second}) {
        EndOfTurnBuff buff;
        buff.targetPlayerId = players[0]->getPlayerId();
        buff.targetCardId = bear->getId();
        buff.goadedBy = players[1]->getPlayerId();
        buff.duration = serverrules::Duration::untilTurnOf(players[1]->getPlayerId());
        game->addEotBuffs({buff});
    }
    ASSERT_EQ(goadIssues(sleuth, players[0]->getPlayerId()), 2);

    GameCommand toCombat;
    toCombat.MutableExtension(Command_SetActivePhase::ext)->set_phase(4); // beginning of combat
    ASSERT_EQ(command(players[0], toCombat), Response::RespOk);
    Server_Card *offer = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
        if (card->isOfferedTrigger() && card->getName() == QStringLiteral("Serene Sleuth")) {
            offer = card;
        }
    }
    ASSERT_NE(offer, nullptr);
    const int before = clues(players[0]);
    ASSERT_EQ(resolve(offer), Response::RespOk);
    EXPECT_EQ(clues(players[0]), before + 2);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    EXPECT_EQ(goadIssues(sleuth, players[0]->getPlayerId()), 0);

    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_EQ(clues(players[0]), before);
    EXPECT_EQ(game->getEotBuffs().size(), 2);
    EXPECT_EQ(goadIssues(sleuth, players[0]->getPlayerId()), 2);
}

/// CR 611.3a: a static ability's effect applies at all times, so "no longer goaded" can't end an Aura's goad (Forge
/// too: unGoad clears the goads and the static re-adds its own). Only the effect goad ends.
TEST_F(T8733Test, NoLongerLeavesAStaticGoadInForce)
{
    startGame();
    Server_Card *bear = place(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *other = place(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *aura = place(players[0], "Test Goad Aura", ZoneNames::TABLE);
    Command_AttachCard attach;
    attach.set_start_zone(ZoneNames::TABLE);
    attach.set_card_id(aura->getId());
    attach.set_target_player_id(players[1]->getPlayerId());
    attach.set_target_zone(ZoneNames::TABLE);
    attach.set_target_card_id(bear->getId());
    ResponseContainer response(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdAttachCard(attach, response, ges), Response::RespOk);
    ASSERT_EQ(resolve(place(players[0], "Test Horn", ZoneNames::STACK)), Response::RespOk);
    ASSERT_EQ(resolve(place(players[0], "Test Calm", ZoneNames::STACK)), Response::RespOk);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    game->setActivePlayer(players[1]->getPlayerId());
    EXPECT_EQ(goadIssues(other, players[1]->getPlayerId()), 1);
}

TEST_F(T8733Test, NoLongerNeverGoadsAnArrivingTarget)
{
    startGame();
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::GRAVE);
    Server_Card *spell = place(players[0], "Test Raise", ZoneNames::STACK);
    ASSERT_EQ(aim(spell, bear), Response::RespOk);
    ASSERT_EQ(resolve(spell), Response::RespOk);
    ASSERT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

} // namespace
