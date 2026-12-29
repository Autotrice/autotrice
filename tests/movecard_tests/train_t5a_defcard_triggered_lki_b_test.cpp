/** @file train_t5a_defcard_triggered_lki_b_test.cpp
 *  @brief LKI-TRIGGERED: the plural Triggered* Defined forms name every object of the event
 *         (TriggeredAttackers / TriggeredBlockers / TriggeredSources / TriggeredTargets) and
 *         TriggeredSpellAbilityTargets names the triggering spell's targets. Scripts are made-up cards.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QMap>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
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
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

const char *kScripts[][2] = {
    // AttackersDeclared: every attacker this trigger matched gets +1/+1 (TriggeredAttackers).
    {"captain", "Name:Test Captain\nManaCost:1 W\nTypes:Creature Human\nPT:1/1\n"
                "T:Mode$ AttackersDeclared | ValidAttackers$ Creature.YouCtrl | ValidAttackersAmount$ GE2 | "
                "AttackingPlayer$ You | Execute$ TrigPump | TriggerZones$ Battlefield\n"
                "SVar:TrigPump:DB$ Pump | Defined$ TriggeredAttackers | NumAtt$ +1\n"},
    // #1995: AttackedTarget$ You: only the creatures attacking you get -1/-0 (Sabotage Strategist).
    {"strategist", "Name:Test Strategist\nManaCost:1 U\nTypes:Creature Human\nPT:1/1\n"
                   "T:Mode$ AttackersDeclared | AttackedTarget$ You | TriggerZones$ Battlefield | Execute$ TrigCurse\n"
                   "SVar:TrigCurse:DB$ Pump | Defined$ TriggeredAttackers | NumAtt$ -1 | IsCurse$ True\n"},
    // Isshin-style doubler: an attack trigger of a permanent its controller controls triggers an additional time.
    {"isshin", "Name:Test Isshin\nManaCost:2 R W\nTypes:Legendary Creature Human\nPT:3/4\n"
               "S:Mode$ Panharmonicon | ValidMode$ Attacks,AttackersDeclared,AttackersDeclaredOneTarget | "
               "ValidCard$ Permanent.YouCtrl | ValidCause$ Creature | Description$ Attack triggers trigger again.\n"},
    // #1995: AttackedTarget$ also limits ValidAttackersAmount$ and TriggerObjectsAttackers$.
    {"amount_watch", "Name:Test Amount Watch\nManaCost:2\nTypes:Artifact\n"
                     "T:Mode$ AttackersDeclared | AttackedTarget$ You | ValidAttackers$ Creature | "
                     "ValidAttackersAmount$ EQ1 | TriggerZones$ Battlefield | Execute$ TrigGain\n"
                     "SVar:TrigGain:DB$ GainLife | LifeAmount$ X\n"
                     "SVar:X:TriggerObjectsAttackers$Amount\n"},
    // DamageDoneOnce: a counter on each creature that dealt combat damage (TriggeredSources).
    {"banner", "Name:Test Banner\nManaCost:2\nTypes:Artifact\n"
               "T:Mode$ DamageDoneOnce | ValidSource$ Creature.YouCtrl | ValidTarget$ Player | CombatDamage$ True | "
               "TriggerZones$ Battlefield | Execute$ TrigCounter\n"
               "SVar:TrigCounter:DB$ PutCounter | Defined$ TriggeredSources | CounterType$ P1P1 | CounterNum$ 1\n"},
    // AttackerBlocked: 1 damage to each creature blocking it (TriggeredBlockers).
    {"wall", "Name:Test Thorn Wall\nManaCost:2 G\nTypes:Creature Plant\nPT:0/4\n"
             "T:Mode$ AttackerBlocked | ValidCard$ Creature.YouCtrl | Execute$ TrigDamage | TriggerZones$ Battlefield\n"
             "SVar:TrigDamage:DB$ DealDamage | Defined$ TriggeredBlockers | NumDmg$ 1\n"},
    // SpellCast: the creatures the triggering spell targets gain flying (TriggeredSpellAbilityTargets).
    {"weaver", "Name:Test Weaver\nManaCost:1 U\nTypes:Creature Human Wizard\nPT:1/1\n"
               "T:Mode$ SpellCast | ValidCard$ Card | ValidActivatingPlayer$ You | IsSingleTarget$ True | "
               "TargetsValid$ Creature.YouCtrl | Execute$ TrigPump | TriggerZones$ Battlefield\n"
               "SVar:TrigPump:DB$ Pump | Defined$ TriggeredSpellAbilityTargets | KW$ Flying\n"},
    // DiscardedAll: the discarded cards come back from the graveyard (TriggeredCards).
    {"warden", "Name:Test Warden\nManaCost:1 W\nTypes:Creature Spirit\nPT:1/1\n"
               "T:Mode$ DiscardedAll | ValidCard$ Card.YouCtrl | Execute$ TrigReturn | TriggerZones$ Battlefield\n"
               "SVar:TrigReturn:DB$ ChangeZone | Defined$ TriggeredCards | Origin$ Graveyard | Destination$ Hand\n"},
    {"single_watch", "Name:Test Single Watcher\nManaCost:2\nTypes:Artifact\n"
                     "T:Mode$ SpellCast | ValidCard$ Card | ValidActivatingPlayer$ You | IsSingleTarget$ True | "
                     "TargetsValid$ Creature.YouCtrl | TriggerZones$ Battlefield | Execute$ TrigDraw\n"
                     "SVar:TrigDraw:DB$ Draw | Defined$ You | NumCards$ 1\n"},
    {"caster", "Name:Test Caster\nManaCost:1 U\nTypes:Creature Human Wizard\nPT:1/1\n"
               "T:Mode$ SpellCast | ValidActivatingPlayer$ You | Execute$ TrigPump | TriggerZones$ Battlefield\n"
               "SVar:TrigPump:DB$ Pump | Defined$ TriggeredCard | PumpZone$ Stack | KW$ Haste\n"},
    {"boon", "Name:Test Twin Boon\nManaCost:1 U\nTypes:Instant\n"
             "A:SP$ Pump | ValidTgts$ Creature | NumAtt$ +1\n"},
    {"one_tgt", "Name:Test One Target\nManaCost:R\nTypes:Instant\nA:SP$ Pump | ValidTgts$ Creature | NumAtt$ 1\n"},
    {"two_tgt", "Name:Test Two Targets\nManaCost:R\nTypes:Instant\n"
                "A:SP$ Pump | ValidTgts$ Creature | TargetMin$ 1 | TargetMax$ 2 | NumAtt$ 1\n"},
    {"rites", "Name:Test Rites\nManaCost:0\nTypes:Sorcery\n"
              "A:SP$ Discard | Cost$ 0 | Defined$ You | NumCards$ 2 | Mode$ Random\n"},
    {"attacker", "Name:Test Attacker\nManaCost:1 R\nTypes:Creature Goblin\nPT:3/3\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"ogre", "Name:Test Ogre\nManaCost:4 G\nTypes:Creature Ogre\nPT:4/4\n"},
    {"brute", "Name:Test Brute\nManaCost:3 G\nTypes:Creature Beast\nPT:5/5\n"},
    // DamageAll: one counter per source of the batch, each source once (TriggeredSources).
    {"pyromancer", "Name:Test Pyromancer\nManaCost:1 R\nTypes:Creature Human Shaman\nPT:1/1\n"
                   "T:Mode$ DamageAll | ValidSource$ Creature.YouCtrl | ValidTarget$ Creature | "
                   "Execute$ TrigCounter | TriggerZones$ Battlefield\n"
                   "SVar:TrigCounter:DB$ PutCounter | Defined$ TriggeredSources | CounterType$ P1P1 | CounterNum$ 1\n"},
    // DamageAll: reads the damaged players, each one once (TriggeredTargets as players).
    {"lifewatch", "Name:Test Life Watch\nManaCost:2\nTypes:Artifact\n"
                  "T:Mode$ DamageAll | ValidSource$ Creature.YouCtrl | ValidTarget$ Player | CombatDamage$ True | "
                  "Execute$ TrigLife | TriggerZones$ Battlefield\n"
                  "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    // DamageDoneOnce: only the Bear among the sources gets the counter (a filtered plural form).
    {"banner_bear",
     "Name:Test Bear Banner\nManaCost:2\nTypes:Artifact\n"
     "T:Mode$ DamageDoneOnce | ValidSource$ Creature.YouCtrl | ValidTarget$ Player | CombatDamage$ True | "
     "TriggerZones$ Battlefield | Execute$ TrigCounter\n"
     "SVar:TrigCounter:DB$ PutCounter | Defined$ TriggeredSources.Bear | CounterType$ P1P1 | "
     "CounterNum$ 1\n"},
    // DamageAll: only the Bear among the damaged cards gets the counter (a filtered plural form).
    {"targetwatch", "Name:Test Target Watch\nManaCost:2\nTypes:Artifact\n"
                    "T:Mode$ DamageAll | ValidSource$ Card | ValidTarget$ Creature | Execute$ TrigCounter | "
                    "TriggerZones$ Battlefield\n"
                    "SVar:TrigCounter:DB$ PutCounter | Defined$ TriggeredTargets.Bear | CounterType$ P1P1 | "
                    "CounterNum$ 1\n"},
    {"sweeper", "Name:Test Sweeper\nManaCost:1 R\nTypes:Sorcery\n"
                "A:SP$ DamageAll | ValidCards$ Creature | NumDmg$ 1\n"},
    // SpellCast: only a Bear target of the triggering spell gains flying (a filtered plural form).
    {"weaver_bear", "Name:Test Bear Weaver\nManaCost:1 U\nTypes:Creature Human Wizard\nPT:1/1\n"
                    "T:Mode$ SpellCast | ValidCard$ Card | ValidActivatingPlayer$ You | IsSingleTarget$ True | "
                    "TargetsValid$ Creature.YouCtrl | Execute$ TrigPump | TriggerZones$ Battlefield\n"
                    "SVar:TrigPump:DB$ Pump | Defined$ TriggeredSpellAbilityTargets.Bear | KW$ Flying\n"},
    // DamageDealtOnce: a counter on every creature the one source damaged (TriggeredTargets).
    {"reaper", "Name:Test Reaper\nManaCost:2\nTypes:Artifact\n"
               "T:Mode$ DamageDealtOnce | ValidSource$ Card | ValidTarget$ Creature | "
               "Execute$ TrigCounter | TriggerZones$ Battlefield\n"
               "SVar:TrigCounter:DB$ PutCounter | Defined$ TriggeredTargets | CounterType$ P1P1 | CounterNum$ 1\n"},
    // DamageDealtOnce: a condition counting the merged damaged things (TriggeredTargets).
    {"tally", "Name:Test Tally\nManaCost:2\nTypes:Artifact\n"
              "T:Mode$ DamageDealtOnce | ValidSource$ Card | ValidTarget$ Creature | "
              "Execute$ TrigLife | TriggerZones$ Battlefield\n"
              "SVar:TrigLife:DB$ GainLife | Defined$ You | LifeAmount$ 2 | ConditionDefined$ TriggeredTargets | "
              "ConditionPresent$ Creature | ConditionCompare$ GE2\n"},
    // SpellCast: a condition on the triggering spell's targets (TriggeredSpellAbilityTargets).
    {"sa_watch", "Name:Test SA Watch\nManaCost:2\nTypes:Artifact\n"
                 "T:Mode$ SpellCast | ValidCard$ Card | ValidActivatingPlayer$ You | Execute$ TrigLife | "
                 "TriggerZones$ Battlefield\n"
                 "SVar:TrigLife:DB$ GainLife | Defined$ You | LifeAmount$ 2 | "
                 "ConditionDefined$ TriggeredSpellAbilityTargets | ConditionPresent$ Bear\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Captain",    "Test Banner",         "Test Thorn Wall",   "Test Weaver",      "Test Warden",
          "Test Caster",     "Test Single Watcher", "Test One Target",   "Test Two Targets", "Test Pyromancer",
          "Test Life Watch", "Test Bear Banner",    "Test Target Watch", "Test Bear Weaver", "Test Brute",
          "Test Sweeper",    "Test Reaper",         "Test Tally",        "Test SA Watch",    "Test Strategist",
          "Test Isshin",     "Test Amount Watch"}) {
        deck.addCard(name, "main");
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Twin Boon", "main");
        deck.addCard("Test Rites", "main");
        deck.addCard("Test Attacker", "main");
        deck.addCard("Test Bear", "main");
    }
    deck.addCard("Test Ogre", "main");
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T5DefcardTriggeredLkiBMoveTest : public ::testing::Test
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
                        // The server only knows P/T from the client's card database; tests set it.
                        static const QMap<QString, QString> pts = {{"Test Bear", "2/2"},
                                                                   {"Test Attacker", "3/3"},
                                                                   {"Test Ogre", "4/4"},
                                                                   {"Test Brute", "5/5"},
                                                                   {"Test Thorn Wall", "0/4"}};
                        if (pts.contains(name)) {
                            card->setPT(pts.value(name));
                        }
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

    Response::ResponseCode moveCmd(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        return send(player, command);
    }

    Response::ResponseCode resolveCmd(Server_Player *player, const Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return send(player, command);
    }

    Response::ResponseCode undoCmd(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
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

    static constexpr int kDeclareAttackers = 5;
    static constexpr int kDeclareBlockers = 6;

    Response::ResponseCode declare(Server_Player *player, const Server_Card *card, int defender)
    {
        Command_DeclareAttacker cmd;
        cmd.set_card_id(card->getId());
        cmd.set_defender_player_id(defender);
        cmd.set_defender_card_id(-1);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdDeclareAttacker(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode confirm(Server_Player *player, Command_ConfirmCombat::Step step)
    {
        Command_ConfirmCombat cmd;
        cmd.set_step(step);
        cmd.set_unconfirm(false);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdConfirmCombat(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode block(Server_Player *player, const Server_Card *blocker, const Server_Card *attacked)
    {
        Command_DeclareBlocker cmd;
        cmd.set_card_id(blocker->getId());
        cmd.set_attacker_player_id(players[0]->getPlayerId());
        cmd.set_attacker_card_id(attacked->getId());
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdDeclareBlocker(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode deal()
    {
        Command_DealCombatDamage cmd;
        GameEventStorage ges;
        const Response::ResponseCode response = players[0]->cmdDealCombatDamage(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode aim(Server_Player *player, const Server_Card *spell, const Server_Card *target)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(spell->getId());
        cmd->set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd->set_target_zone(target->getZone()->getName().toStdString());
        cmd->set_target_card_id(target->getId());
        return send(player, command);
    }

    int counter(Server_Card *card) const
    {
        return card->getCounter(card->counterIdForType(QStringLiteral("P1P1")));
    }
};

// AttackersDeclared: TriggeredAttackers pumps every attacker the trigger matched, and undo takes it back.
TEST_F(T5DefcardTriggeredLkiBMoveTest, AttackersDeclaredPumpsEveryAttacker)
{
    startGame();
    place(players[0], "Test Captain", ZoneNames::TABLE);
    Server_Card *goblin = place(players[0], "Test Attacker", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    game->setActivePhase(kDeclareAttackers);
    ASSERT_EQ(declare(players[0], goblin, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(declare(players[0], bear, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(confirm(players[0], Command_ConfirmCombat::ATTACKERS), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_EQ(serverrules::factsOf(server.library, goblin, true).power, 4);
    EXPECT_EQ(serverrules::factsOf(server.library, bear, true).power, 3);

    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(serverrules::factsOf(server.library, goblin, true).power, 3);
    EXPECT_EQ(serverrules::factsOf(server.library, bear, true).power, 2);
}

// #1995: AttackedTarget$ You names only the attackers attacking the watcher's controller, not those attacking
// another player in the same declaration.
TEST_F(T5DefcardTriggeredLkiBMoveTest, AttackedTargetYouNamesOnlyTheCreaturesAttackingYou)
{
    startGame();
    place(players[1], "Test Strategist", ZoneNames::TABLE);
    Server_Card *goblin = place(players[0], "Test Attacker", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    game->setActivePhase(kDeclareAttackers);
    ASSERT_EQ(declare(players[0], goblin, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(declare(players[0], bear, players[2]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(confirm(players[0], Command_ConfirmCombat::ATTACKERS), Response::RespOk);
    ASSERT_EQ(offers(players[1]).size(), 1);
    ASSERT_EQ(resolveCmd(players[1], offers(players[1]).first()), Response::RespOk);
    EXPECT_EQ(serverrules::factsOf(server.library, goblin, true).power, 2) << "attacks the Strategist's controller";
    EXPECT_EQ(serverrules::factsOf(server.library, bear, true).power, 2) << "attacks someone else";
}

// #1995: the doubler's extra trigger names the same attackers as the first one.
TEST_F(T5DefcardTriggeredLkiBMoveTest, ADoubledAttackedTargetTriggerNamesTheSameAttackers)
{
    startGame();
    place(players[1], "Test Strategist", ZoneNames::TABLE);
    place(players[1], "Test Isshin", ZoneNames::TABLE);
    Server_Card *goblin = place(players[0], "Test Attacker", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    game->setActivePhase(kDeclareAttackers);
    ASSERT_EQ(declare(players[0], goblin, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(declare(players[0], bear, players[2]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(confirm(players[0], Command_ConfirmCombat::ATTACKERS), Response::RespOk);
    // The two identical triggers share one stack token; its members take its place one resolve at a time.
    ASSERT_EQ(offers(players[1]).size(), 1);
    ASSERT_EQ(offers(players[1]).first()->getOfferCount(), 2);
    ASSERT_EQ(resolveCmd(players[1], offers(players[1]).first()), Response::RespOk);
    ASSERT_EQ(offers(players[1]).size(), 1);
    ASSERT_EQ(resolveCmd(players[1], offers(players[1]).first()), Response::RespOk);
    EXPECT_EQ(serverrules::factsOf(server.library, goblin, true).power, 1) << "-1/-0 twice";
    EXPECT_EQ(serverrules::factsOf(server.library, bear, true).power, 2);
}

// Attacking only another player sets nothing off.
TEST_F(T5DefcardTriggeredLkiBMoveTest, AttackedTargetYouIgnoresAttacksOnOthers)
{
    startGame();
    place(players[1], "Test Strategist", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    game->setActivePhase(kDeclareAttackers);
    ASSERT_EQ(declare(players[0], bear, players[2]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(confirm(players[0], Command_ConfirmCombat::ATTACKERS), Response::RespOk);
    EXPECT_TRUE(offers(players[1]).isEmpty());
}

// #1995: AttackedTarget$ You also limits ValidAttackersAmount$ and TriggerObjectsAttackers$: of two attackers,
// only the one attacking the watcher's controller counts (EQ1 matches, and the amount is 1).
TEST_F(T5DefcardTriggeredLkiBMoveTest, AttackedTargetLimitsValidAttackersAmount)
{
    startGame();
    place(players[1], "Test Amount Watch", ZoneNames::TABLE);
    Server_Card *goblin = place(players[0], "Test Attacker", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    game->setActivePhase(kDeclareAttackers);
    ASSERT_EQ(declare(players[0], goblin, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(declare(players[0], bear, players[2]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(confirm(players[0], Command_ConfirmCombat::ATTACKERS), Response::RespOk);
    ASSERT_EQ(offers(players[1]).size(), 1);
    const int life = players[1]->getLifeTotal();
    ASSERT_EQ(resolveCmd(players[1], offers(players[1]).first()), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), life + 1) << "only the attacker at You is counted";
}

// DamageDoneOnce: TriggeredSources puts a counter on each creature that dealt combat damage, once.
TEST_F(T5DefcardTriggeredLkiBMoveTest, DamageDoneOnceCountersEverySource)
{
    startGame();
    place(players[0], "Test Banner", ZoneNames::TABLE);
    Server_Card *goblin = place(players[0], "Test Attacker", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    game->setActivePhase(kDeclareAttackers);
    ASSERT_EQ(declare(players[0], goblin, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(declare(players[0], bear, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(confirm(players[0], Command_ConfirmCombat::ATTACKERS), Response::RespOk);
    game->setActivePhase(kDeclareBlockers);
    ASSERT_EQ(confirm(players[1], Command_ConfirmCombat::BLOCKERS), Response::RespOk);
    ASSERT_EQ(deal(), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1) << "one DamageDoneOnce offer for the batch";
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_EQ(counter(goblin), 1);
    EXPECT_EQ(counter(bear), 1);

    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(counter(goblin), 0);
    EXPECT_EQ(counter(bear), 0);
}

// AttackerBlocked: TriggeredBlockers deals damage to every blocker, not only the one the record keeps.
TEST_F(T5DefcardTriggeredLkiBMoveTest, AttackerBlockedDamagesEveryBlocker)
{
    startGame();
    place(players[0], "Test Thorn Wall", ZoneNames::TABLE);
    Server_Card *goblin = place(players[0], "Test Attacker", ZoneNames::TABLE);
    Server_Card *bear = place(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *ogre = place(players[1], "Test Ogre", ZoneNames::TABLE);
    game->setActivePhase(kDeclareAttackers);
    ASSERT_EQ(declare(players[0], goblin, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(confirm(players[0], Command_ConfirmCombat::ATTACKERS), Response::RespOk);
    game->setActivePhase(kDeclareBlockers);
    ASSERT_EQ(block(players[1], bear, goblin), Response::RespOk);
    ASSERT_EQ(block(players[1], ogre, goblin), Response::RespOk);
    ASSERT_EQ(confirm(players[1], Command_ConfirmCombat::BLOCKERS), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_EQ(bear->getDamage(), 1);
    EXPECT_EQ(ogre->getDamage(), 1);
}

// SpellCast: TriggeredSpellAbilityTargets names the creature the triggering spell targets.
TEST_F(T5DefcardTriggeredLkiBMoveTest, SpellCastPumpsTheSpellTarget)
{
    startGame();
    place(players[0], "Test Weaver", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *boon = place(players[0], "Test Twin Boon", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], boon, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(aim(players[0], boon, bear), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1) << "the spell-cast trigger is offered";
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_TRUE(serverrules::factsOf(server.library, bear, true).keywords.contains("Flying"));
}

// A copy of the existing IsSingleTarget test, to compare the harness with event_triggers_test.
TEST_F(T5DefcardTriggeredLkiBMoveTest, CopyOfExistingSingleTargetTest)
{
    startGame();
    place(players[0], "Test Single Watcher", ZoneNames::TABLE);
    Server_Card *mine = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *mine2 = place(players[0], "Test Bear", ZoneNames::TABLE);

    Server_Card *two = place(players[0], "Test Two Targets", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], two, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(aim(players[0], two, mine), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "it may still take a second target";
    ASSERT_EQ(aim(players[0], two, mine2), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "two targets";

    Server_Card *one = place(players[0], "Test One Target", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], one, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(aim(players[0], one, mine), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    EXPECT_EQ(offers(players[0])[0]->getName(), "Test Single Watcher");
}

// DiscardedAll: TriggeredCards returns every card of the discard batch.
TEST_F(T5DefcardTriggeredLkiBMoveTest, DiscardedAllReturnsEveryCard)
{
    startGame();
    place(players[0], "Test Warden", ZoneNames::TABLE);
    Server_Card *first = place(players[0], "Test Bear", ZoneNames::HAND);
    Server_Card *second = place(players[0], "Test Ogre", ZoneNames::HAND);
    Server_Card *rites = place(players[0], "Test Rites", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], rites, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], rites), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 3) << "the two cards and the spell";
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_TRUE(zone(players[0], ZoneNames::HAND)->getCards().contains(first));
    EXPECT_TRUE(zone(players[0], ZoneNames::HAND)->getCards().contains(second));
}

// DamageAll: one source damaging two objects is named once, so PutCounter puts one counter on it.
TEST_F(T5DefcardTriggeredLkiBMoveTest, DamageAllNamesAMergedSourceOnce)
{
    startGame();
    place(players[0], "Test Pyromancer", ZoneNames::TABLE);
    Server_Card *brute = place(players[0], "Test Brute", ZoneNames::TABLE);
    Server_Card *first = place(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *second = place(players[1], "Test Bear", ZoneNames::TABLE);
    game->setActivePhase(kDeclareAttackers);
    ASSERT_EQ(declare(players[0], brute, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(confirm(players[0], Command_ConfirmCombat::ATTACKERS), Response::RespOk);
    game->setActivePhase(kDeclareBlockers);
    ASSERT_EQ(block(players[1], first, brute), Response::RespOk);
    ASSERT_EQ(block(players[1], second, brute), Response::RespOk);
    ASSERT_EQ(confirm(players[1], Command_ConfirmCombat::BLOCKERS), Response::RespOk);
    // #2347: the attacking player divides a multi-blocker attack; the deal waits for the answer, which deals.
    ASSERT_EQ(deal(), Response::RespContextError) << "the division question waits";
    ASSERT_NE(game->getPendingResolve(), nullptr);
    int division = -1;
    for (int i = 0; i < game->getPendingResolve()->spec.options.size(); ++i) {
        if (game->getPendingResolve()->spec.options[i].label == QStringLiteral("2 to Test Bear, 3 to Test Bear")) {
            division = i;
        }
    }
    ASSERT_GE(division, 0) << "the division that damages both blockers is on offer";
    Command_PromptResponse answer;
    answer.set_prompt_id(game->getPendingResolve()->promptId);
    answer.add_option(unsigned(division));
    GameEventStorage dealt;
    ASSERT_EQ(players[0]->cmdPromptResponse(answer, rc, dealt), Response::RespOk);
    dealt.sendToGame(game);
    ASSERT_EQ(offers(players[0]).size(), 1);
    Server_Card *offer = offers(players[0]).first();
    EXPECT_EQ(offer->getOfferedEvent().eventSources.size(), 1) << "the two hits name their one source once";
    EXPECT_EQ(offer->getOfferedEvent().eventTargets.size(), 2) << "both blockers were damaged";
    ASSERT_EQ(resolveCmd(players[0], offer), Response::RespOk);
    EXPECT_EQ(counter(brute), 1) << "not one counter per hit";
}

// DamageAll: a player damaged twice in the batch is named once (TriggeredTargets as players).
TEST_F(T5DefcardTriggeredLkiBMoveTest, DamageAllNamesADamagedPlayerOnce)
{
    startGame();
    place(players[0], "Test Life Watch", ZoneNames::TABLE);
    Server_Card *goblin = place(players[0], "Test Attacker", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    game->setActivePhase(kDeclareAttackers);
    ASSERT_EQ(declare(players[0], goblin, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(declare(players[0], bear, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(confirm(players[0], Command_ConfirmCombat::ATTACKERS), Response::RespOk);
    game->setActivePhase(kDeclareBlockers);
    ASSERT_EQ(confirm(players[1], Command_ConfirmCombat::BLOCKERS), Response::RespOk);
    ASSERT_EQ(deal(), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    EXPECT_EQ(offers(players[0]).first()->getOfferedEventAmount(), 5) << "both attackers' damage is in the offer";
    const QList<int> damaged = offers(players[0]).first()->getOfferedEvent().eventTargetPlayers;
    EXPECT_EQ(damaged.size(), 1) << "the player was hit twice but is listed once";
    EXPECT_EQ(damaged.value(0), players[1]->getPlayerId());
}

// DamageDoneOnce: TriggeredSources.Bear keeps only the Bear among the merged sources.
TEST_F(T5DefcardTriggeredLkiBMoveTest, TriggeredSourcesSelectorKeepsMatchingCards)
{
    startGame();
    place(players[0], "Test Bear Banner", ZoneNames::TABLE);
    Server_Card *goblin = place(players[0], "Test Attacker", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    game->setActivePhase(kDeclareAttackers);
    ASSERT_EQ(declare(players[0], goblin, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(declare(players[0], bear, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(confirm(players[0], Command_ConfirmCombat::ATTACKERS), Response::RespOk);
    game->setActivePhase(kDeclareBlockers);
    ASSERT_EQ(confirm(players[1], Command_ConfirmCombat::BLOCKERS), Response::RespOk);
    ASSERT_EQ(deal(), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    EXPECT_EQ(offers(players[0]).first()->getOfferedEvent().eventSources.size(), 2)
        << "both attackers are sources of the one offer";
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_EQ(counter(goblin), 0) << "the selector drops the Goblin";
    EXPECT_EQ(counter(bear), 1);
}

// DamageAll: TriggeredTargets.Bear keeps only the Bear among the damaged cards.
TEST_F(T5DefcardTriggeredLkiBMoveTest, TriggeredTargetsSelectorKeepsMatchingCards)
{
    startGame();
    place(players[0], "Test Target Watch", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *wall = place(players[0], "Test Thorn Wall", ZoneNames::TABLE);
    Server_Card *sweeper = place(players[0], "Test Sweeper", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], sweeper, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], sweeper), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    EXPECT_EQ(offers(players[0]).first()->getOfferedEvent().eventTargets.size(), 2) << "both creatures were damaged";
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_EQ(counter(bear), 1);
    EXPECT_EQ(counter(wall), 0) << "the selector drops the Wall";
}

// SpellCast: TriggeredSpellAbilityTargets.Bear keeps only a Bear target of the triggering spell.
TEST_F(T5DefcardTriggeredLkiBMoveTest, TriggeredSpellAbilityTargetsSelectorKeepsMatchingCards)
{
    startGame();
    place(players[0], "Test Bear Weaver", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *goblin = place(players[0], "Test Attacker", ZoneNames::TABLE);

    Server_Card *boon = place(players[0], "Test Twin Boon", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], boon, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(aim(players[0], boon, goblin), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_FALSE(serverrules::factsOf(server.library, goblin, true).keywords.contains("Flying"))
        << "the selector drops the Goblin";
    ASSERT_EQ(resolveCmd(players[0], boon), Response::RespOk);

    Server_Card *second = place(players[0], "Test Twin Boon", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], second, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(aim(players[0], second, bear), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_TRUE(serverrules::factsOf(server.library, bear, true).keywords.contains("Flying"));
}

// DamageDealtOnce: one source damaging two creatures names both (TriggeredTargets), not only the first.
TEST_F(T5DefcardTriggeredLkiBMoveTest, DamageDealtOnceNamesEveryDamagedCreature)
{
    startGame();
    place(players[0], "Test Reaper", ZoneNames::TABLE);
    Server_Card *first = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *second = place(players[0], "Test Thorn Wall", ZoneNames::TABLE);
    Server_Card *sweeper = place(players[0], "Test Sweeper", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], sweeper, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], sweeper), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1) << "one DamageDealtOnce offer for the source";
    Server_Card *offer = offers(players[0]).first();
    EXPECT_EQ(offer->getOfferedEvent().eventTargets.size(), 2) << "both creatures were damaged";
    ASSERT_EQ(resolveCmd(players[0], offer), Response::RespOk);
    EXPECT_EQ(counter(first), 1);
    EXPECT_EQ(counter(second), 1) << "not only the first damaged object";
}

// DamageDealtOnce: a condition counting TriggeredTargets sees every damaged creature (GE2 holds).
TEST_F(T5DefcardTriggeredLkiBMoveTest, DamageDealtOnceConditionCountsEveryTarget)
{
    startGame();
    place(players[0], "Test Tally", ZoneNames::TABLE);
    place(players[0], "Test Bear", ZoneNames::TABLE);
    place(players[0], "Test Thorn Wall", ZoneNames::TABLE);
    Server_Card *sweeper = place(players[0], "Test Sweeper", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], sweeper, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], sweeper), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    const int life = players[0]->getLifeTotal();
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), life + 2) << "two damaged creatures satisfy GE2";
}

// SpellCast: a condition on TriggeredSpellAbilityTargets reads the triggering spell's target.
TEST_F(T5DefcardTriggeredLkiBMoveTest, SpellCastConditionReadsTheSpellTargets)
{
    startGame();
    place(players[0], "Test SA Watch", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *boon = place(players[0], "Test Twin Boon", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], boon, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(aim(players[0], boon, bear), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    const int life = players[0]->getLifeTotal();
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), life + 2) << "the Bear target satisfies the condition";
}

} // namespace
