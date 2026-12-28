/** @file combat_restrictions_test.cpp
 *  @brief Tests for combatRestrictionIssues(): the advisory issues combat-restriction statics imply. Scripts are
 * made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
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
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_designation.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_combat_changed.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_joined.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_game_state_changed.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/combat_restriction.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/untap_other_static.h>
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
    bool hasLibrary = true;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return hasLibrary ? &library : nullptr;
    }
};

const char *kScripts[][2] = {
    {"defwall", "Name:Test Defwall\nManaCost:1 W\nTypes:Enchantment\nS:Mode$ CantBlockBy | ValidAttacker$ "
                "Creature.YouCtrl | IsPresent$ Enchantment.DefenderCtrl\n"},
    {"plainench", "Name:Test Plain Ench\nManaCost:1 W\nTypes:Enchantment\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"moat", "Name:Test Moat\nManaCost:2 W\nTypes:Enchantment\nS:Mode$ CantAttack | ValidCard$ Creature.OppCtrl\n"},
    {"fog", "Name:Test Fog Bank\nManaCost:1 W\nTypes:Enchantment\nS:Mode$ CantBlock | ValidCard$ Creature.Other\n"},
    {"veil", "Name:Test Veil\nManaCost:1 U\nTypes:Enchantment\nS:Mode$ CantBlockBy | ValidAttacker$ Creature.YouCtrl | "
             "ValidBlocker$ Creature.OppCtrl\n"},
    {"horde", "Name:Test Horde\nManaCost:1 R\nTypes:Enchantment\nS:Mode$ MinMaxBlocker | ValidCard$ Creature.YouCtrl | "
              "Min$ 2 | Max$ 3\n"},
    {"rage", "Name:Test Rage\nManaCost:1 R\nTypes:Enchantment\nS:Mode$ MustAttack | ValidCreature$ Creature.YouCtrl\n"},
    {"tax",
     "Name:Test Tax\nManaCost:1 W\nTypes:Enchantment\nS:Mode$ CantAttackUnless | ValidCard$ Creature | Cost$ 2\n"},
    {"reach",
     "Name:Test Reach\nManaCost:1 G\nTypes:Enchantment\nS:Mode$ CanAttackDefender | ValidCard$ Creature.YouCtrl\n"},
    {"cond", "Name:Test Cond\nManaCost:1 W\nTypes:Enchantment\nS:Mode$ CantAttack | ValidCard$ Creature | IsPresent$ "
             "Creature.YouCtrl\n"},
    {"condx", "Name:Test Condx\nManaCost:1 W\nTypes:Enchantment\nS:Mode$ CantAttack | ValidCard$ Creature | "
              "IsPresent2$ Creature.YouCtrl\n"},
    {"swamphold", "Name:Test Swamphold\nManaCost:1 W\nTypes:Enchantment\nS:Mode$ CantAttack | ValidCard$ Creature | "
                  "UnlessDefender$ controlsForest\n"},
    {"turnwall", "Name:Test Turnwall\nManaCost:1 W\nTypes:Enchantment\nS:Mode$ CantBlockBy | ValidAttacker$ "
                 "Creature.YouCtrl | ValidBlocker$ Creature.OppCtrl | Condition$ PlayerTurn\n"},
    {"negswamp", "Name:Test NegSwamp\nManaCost:1 W\nTypes:Enchantment\nS:Mode$ CantAttack | ValidCard$ Creature | "
                 "UnlessDefender$ !controlsForest\n"},
    {"crown", "Name:Test Crown\nManaCost:1 W\nTypes:Enchantment\nS:Mode$ CantAttack | ValidCard$ Creature | "
              "UnlessDefender$ isMonarch,IsPoisoned\n"},
    {"swarm", "Name:Test Swarm\nManaCost:1 W\nTypes:Enchantment\nS:Mode$ CantAttack | ValidCard$ Creature | "
              "UnlessDefender$ hasFewerCreaturesInPlayThanYou\n"},
    {"condreach", "Name:Test CondReach\nManaCost:1 G\nTypes:Enchantment\nS:Mode$ CanAttackDefender | ValidCard$ "
                  "Creature.YouCtrl | IsPresent$ Artifact.YouCtrl\n"},
    {"glimmer", "Name:Test Glimmer\nManaCost:1 W\nTypes:Creature Glimmer\nPT:1/1\n"},
    {"wall", "Name:Test Wall\nManaCost:1\nTypes:Creature Wall\nPT:0/4\nK:Defender\n"},
    {"gift", "Name:Test Gift\nManaCost:1 W\nTypes:Enchantment\nS:Mode$ Continuous | Affected$ Creature.YouCtrl | "
             "AddKeyword$ Flying | Condition$ TestNeverSupported\n"},
    {"prison", "Name:Test Prison\nManaCost:2 W\nTypes:Enchantment\nS:Mode$ CantAttackUnless | ValidCard$ Creature | "
               "Target$ You | Cost$ 2\n"},
    {"annex", "Name:Test Annex\nManaCost:3 W\nTypes:Enchantment\nS:Mode$ CantAttackUnless | ValidCard$ Creature | "
              "Target$ You,Planeswalker.YouCtrl | Cost$ 2\n"},
    {"archon", "Name:Test Archon\nManaCost:6 W W W\nTypes:Creature Archon\nPT:5/6\nS:Mode$ CantAttack | ValidCard$ "
               "Creature | Target$ You\n"},
    {"xantcha", "Name:Test Xantcha\nManaCost:2 B R\nTypes:Creature Test\nPT:2/2\nS:Mode$ CantAttack | ValidCard$ "
                "Card.Self | Target$ Player.CardOwner,Planeswalker.ControlledBy Player.CardOwner\n"},
    {"walker", "Name:Test Walker\nManaCost:3 U\nTypes:Legendary Planeswalker Test\nLoyalty:3\n"},
    // TARGET-SELECTOR: Target$ as a generic permanent/planeswalker ValidCard$ selector (Jace.YouCtrl-style,
    // Planeswalker.OppCtrl), not just the literal You / Planeswalker.YouCtrl / Permanent.YouCtrl.
    {"jaceguard", "Name:Test Jace Guard\nManaCost:1 U\nTypes:Enchantment\nS:Mode$ CantAttack | ValidCard$ Creature | "
                  "Target$ Jace.YouCtrl\n"},
    {"jacewalker", "Name:Test Jace Walker\nManaCost:3 U\nTypes:Legendary Planeswalker Jace\nLoyalty:5\n"},
    {"oppwatch", "Name:Test Opp Watch\nManaCost:1 U\nTypes:Enchantment\nS:Mode$ CantAttack | ValidCard$ Creature | "
                 "Target$ Planeswalker.OppCtrl\n"},
    {"tower", "Name:Test Tower\nManaCost:no cost\nTypes:Land\nS:Mode$ Continuous | Affected$ You | SetMaxHandSize$ "
              "Unlimited\nA:AB$ Mana | Cost$ T | Produced$ C\n"},
    {"globallib", "Name:Test Global Library\nManaCost:4 U\nTypes:Enchantment\nS:Mode$ Continuous | Affected$ Player | "
                  "SetMaxHandSize$ Unlimited\n"},
    {"smallhand",
     "Name:Test Small Hand\nManaCost:2 B\nTypes:Artifact\nS:Mode$ Continuous | Affected$ You | SetMaxHandSize$ 5\n"},
    {"shrink", "Name:Test Shrink\nManaCost:3 B\nTypes:Enchantment\nS:Mode$ Continuous | Affected$ Opponent | "
               "RaiseMaxHandSize$ -3\n"},
    {"muse",
     "Name:Test Muse\nManaCost:3\nTypes:Artifact Creature Elf\nPT:3/3\nS:Mode$ UntapOtherPlayer | ValidCard$ "
     "Creature.YouCtrl | Description$ Untap all creatures you control during each other player's untap step.\n"},
    {"selfrock", "Name:Test Self Rock\nManaCost:2\nTypes:Artifact\nS:Mode$ UntapOtherPlayer | ValidCard$ Card.Self | "
                 "Description$ Untap during each other player's untap step.\n"},
    {"gatedmuse", "Name:Test Gated Muse\nManaCost:2\nTypes:Enchantment\nS:Mode$ UntapOtherPlayer | ValidCard$ "
                  "Creature.YouCtrl | IsPresent$ Card.Self+counters_GE4_QUEST\n"},
    {"emblemhost", "Name:Test Emblem Host\nManaCost:2\nTypes:Artifact\nSVar:S1:Mode$ UntapOtherPlayer | ValidCard$ "
                   "Permanent.YouCtrl | ValidPlayer$ Opponent\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    // COMBAT-RESTRICT-2: combined modes
    {"stasis",
     "Name:Test Stasis\nManaCost:2 W\nTypes:Enchantment\nS:Mode$ CantAttack,CantBlock | ValidCard$ Creature.OppCtrl\n"},
    {"shackle", "Name:Test Shackle\nManaCost:2 W\nTypes:Enchantment\nS:Mode$ CantAttack,CantBlock,CantBeActivated | "
                "ValidCard$ Creature.OppCtrl | ValidSA$ Activated.!ManaAbility\n"},
    // W12-CANTATTACK
    {"lobsterban", "Name:Test Lobster Ban\nManaCost:1 W\nTypes:Enchantment\nS:Mode$ CantAttack,CantBlock | ValidCard$ "
                   "Creature.namedTest Bear\n"},
    {"legion",
     "Name:Test Legion\nManaCost:1 W\nTypes:Enchantment\nS:Mode$ CantAttack | ValidCard$ Creature.!namedTest Bear\n"},
    {"auraward", "Name:Test Aura Ward\nManaCost:1 W\nTypes:Enchantment\nS:Mode$ CantAttack | ValidCard$ "
                 "Creature.EnchantedBy Aura.YouCtrl | Target$ You\n"},
    {"leash", "Name:Test Leash\nManaCost:1 W\nTypes:Enchantment Aura\nK:Enchant:Creature\nS:Mode$ Continuous | "
              "Affected$ Creature.EnchantedBy | AddPower$ 0\n"},
    {"bridge", "Name:Test Bridge\nManaCost:1 W\nTypes:Artifact\nSVar:X:Count$ValidHand Card.YouOwn\nS:Mode$ CantAttack "
               "| ValidCard$ Creature.powerGTX\n"},
    {"queen", "Name:Test Queen\nManaCost:1 W\nTypes:Enchantment\nS:Mode$ CantAttack | ValidCard$ Creature.powerLE2 | "
              "Condition$ Monarch | Target$ You\n"},
    {"mindful", "Name:Test Mindful\nManaCost:1 W\nTypes:Enchantment\nS:Mode$ CantAttack | ValidCard$ Creature.OppCtrl "
                "| IsPresent$ Card.YouOwn | PresentZone$ Hand | PresentCompare$ LE0\n"},
    {"gargoyle", "Name:Test Gargoyle\nManaCost:1 W\nTypes:Enchantment\nS:Mode$ CantAttack | ValidCard$ Creature | "
                 "UnlessDefender$ HasCardsInGraveyard_Card_GE2\n"},
    {"selfbite", "Name:Test Self Bite\nManaCost:1 R\nTypes:Creature\nPT:1/1\nS:Mode$ CantAttack | ValidCard$ Card.Self "
                 "| Target$ Player.attackedBySourceThisTurn\n"},
    // DECLARES-COMBAT: controller overrides
    {"warlord", "Name:Test Warlord\nManaCost:2 R\nTypes:Creature Human Soldier\nPT:2/2\n"
                "S:Mode$ Continuous | Affected$ Player | DeclaresAttackers$ You | DeclaresBlockers$ You\n"},
    {"plans", "Name:Test Plans\nManaCost:2 R\nTypes:Enchantment\n"
              "S:Mode$ Continuous | Affected$ Player | DeclaresBlockers$ AttackingPlayer\n"},
    {"evenward", "Name:Test Even Ward\nManaCost:2 W\nTypes:Enchantment\nS:Mode$ CantBlockBy | ValidAttacker$ "
                 "Creature.YouCtrl | ValidBlocker$ Creature.cmcEven\n"},
    {"rally", "Name:Test Rally\nManaCost:1 R\nTypes:Enchantment\nS:Mode$ AttackRequirement | ValidCard$ "
              "Creature.YouCtrl | ValidAttacker$ Creature.YouCtrl\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (const char *name : {"Test Defwall",    "Test Plain Ench", "Test Moat",        "Test Fog Bank",
                             "Test Veil",       "Test Horde",      "Test Rage",        "Test Tax",
                             "Test Wall",       "Test Wall",       "Test Condx",       "Test Swamphold",
                             "Test Turnwall",   "Test NegSwamp",   "Test Crown",       "Test Swarm",
                             "Test CondReach",  "Armored Galleon", "Test Reach",       "Test Cond",
                             "Test Gift",       "Test Prison",     "Test Annex",       "Test Archon",
                             "Test Walker",     "Test Xantcha",    "Test Tower",       "Test Global Library",
                             "Test Small Hand", "Test Shrink",     "Test Muse",        "Test Self Rock",
                             "Test Gated Muse", "Battering Wurm",  "Aura Gnarlid",     "Cynical Loner",
                             "Test Glimmer",    "Test Jace Guard", "Test Jace Walker", "Test Opp Watch"}) {
        deck.addCard(name, "main");
    }
    for (const char *name : {"Test Stasis", "Test Shackle", "Test Lobster Ban", "Test Legion", "Test Aura Ward",
                             "Test Leash", "Test Bridge", "Test Queen", "Test Mindful", "Test Gargoyle", "Test Glimmer",
                             "Test Self Bite", "Test Warlord", "Test Plans", "Test Even Ward", "Test Rally"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class RestrictionTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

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

    void startGame(bool automate = true, bool commanderRules = false)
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
                          .commanderRules = commanderRules,
                          .automateCardEffects = automate};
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
        ASSERT_EQ(game->getActivePlayer(), 0);
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to the battlefield.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, to)->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, to)->getCards()) {
                        if (!before.contains(moved)) {
                            // A permanent a test puts onto the battlefield counts as having been there since the
                            // turn began (CR 302.6); the summoning-sickness issue has its own test.
                            moved->setSummoningSick(false);
                            return moved;
                        }
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static CombatAttack attack(const Server_Card *attacker,
                               int attackerPlayer,
                               int defender,
                               QList<QPair<int, const Server_Card *>> blockers = {})
    {
        CombatAttack result;
        result.attackerPlayerId = attackerPlayer;
        result.attackerCardId = attacker->getId();
        result.defenderPlayerId = defender;
        for (const auto &[player, card] : blockers) {
            result.blockers.append({player, card->getId()});
        }
        return result;
    }

    QList<CombatIssue> issues(const QList<CombatAttack> &attacks, bool blockersDeclared = false)
    {
        return combatRestrictionIssues(game, server.library, attacks, blockersDeclared);
    }
};

} // namespace

TEST_F(RestrictionTest, CantAttackNamesTheAttackerAndTheSource)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *theirBear = put(players[1], "Test Bear");
    put(players[1], "Test Moat");
    const auto result = issues({attack(bear, 0, 1)});
    ASSERT_EQ(result.size(), 1);
    EXPECT_EQ(result[0].playerId, 0);
    EXPECT_EQ(result[0].cardId, bear->getId());
    EXPECT_TRUE(result[0].reason.contains("Test Moat"));
    // The controller's own creature is not OppCtrl.
    EXPECT_TRUE(issues({attack(theirBear, 1, 0)}).isEmpty());
}

TEST_F(RestrictionTest, CantBlockNamesTheBlocker)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *blocker = put(players[1], "Test Bear");
    put(players[1], "Test Fog Bank");
    const auto result = issues({attack(bear, 0, 1, {{1, blocker}})});
    ASSERT_EQ(result.size(), 1);
    EXPECT_EQ(result[0].playerId, 1);
    EXPECT_EQ(result[0].cardId, blocker->getId());
    EXPECT_TRUE(result[0].reason.contains("Test Fog Bank"));
    EXPECT_TRUE(issues({attack(bear, 0, 1)}).isEmpty());
}

TEST_F(RestrictionTest, CantBeBlockedNeedsAMatchingBlocker)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *theirs = put(players[1], "Test Bear");
    Server_Card *mine = put(players[0], "Test Bear");
    put(players[0], "Test Veil");
    const auto result = issues({attack(bear, 0, 1, {{1, theirs}})});
    ASSERT_EQ(result.size(), 1);
    EXPECT_EQ(result[0].cardId, theirs->getId());
    EXPECT_TRUE(result[0].reason.contains("Test Veil"));
    EXPECT_TRUE(issues({attack(bear, 0, 1, {{0, mine}})}).isEmpty()); // not an opponent's creature
    EXPECT_TRUE(issues({attack(bear, 0, 1)}).isEmpty());
}

TEST_F(RestrictionTest, BlockerCountOutsideMinMax)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *b1 = put(players[1], "Test Bear");
    Server_Card *b2 = put(players[1], "Test Bear");
    Server_Card *b3 = put(players[1], "Test Bear");
    Server_Card *b4 = put(players[1], "Test Bear");
    put(players[0], "Test Horde");
    EXPECT_EQ(issues({attack(bear, 0, 1, {{1, b1}})}, true).size(), 1);
    EXPECT_TRUE(issues({attack(bear, 0, 1, {{1, b1}})}, false).isEmpty());
    EXPECT_TRUE(issues({attack(bear, 0, 1, {{1, b1}, {1, b2}})}, true).isEmpty());
    EXPECT_TRUE(issues({attack(bear, 0, 1, {{1, b1}, {1, b2}, {1, b3}})}, true).isEmpty());
    const auto four = issues({attack(bear, 0, 1, {{1, b1}, {1, b2}, {1, b3}, {1, b4}})}, true);
    ASSERT_EQ(four.size(), 1);
    EXPECT_EQ(four[0].cardId, bear->getId());
    EXPECT_TRUE(four[0].reason.contains("Test Horde"));
    EXPECT_TRUE(issues({attack(bear, 0, 1)}, true).isEmpty()); // no blockers is always fine
}

TEST_F(RestrictionTest, MustAttackNamesTheCreatureThatStayedHome)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *home = put(players[0], "Test Bear");
    Server_Card *tapped = put(players[0], "Test Bear");
    put(players[0], "Test Rage");
    GameEventStorage ges;
    players[0]->setCardAttrHelper(ges, 0, ZoneNames::TABLE, tapped->getId(), AttrTapped, "1");
    const auto result = issues({attack(bear, 0, 1)});
    ASSERT_EQ(result.size(), 1);
    EXPECT_EQ(result[0].playerId, 0);
    EXPECT_EQ(result[0].cardId, home->getId());
    EXPECT_TRUE(result[0].reason.contains("Test Rage"));
    // Even with nobody declared yet, the creatures that stay home are reported (#4306).
    QStringList undeclared;
    for (const CombatIssue &issue : issues({})) {
        if (issue.cardId == home->getId()) {
            undeclared.append(issue.reason);
        }
    }
    ASSERT_EQ(undeclared.size(), 1);
    EXPECT_TRUE(undeclared.first().contains("must attack if able because of Test Rage"));
    EXPECT_TRUE(issues({attack(bear, 0, 1), attack(home, 0, 1)}).isEmpty());
}

// ATTACK-REQUIREMENT: "if a creature you control attacks, each creature you control attacks if able".
TEST_F(RestrictionTest, AttackRequirementNamesTheCreatureThatStayedHome)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *home = put(players[0], "Test Bear");
    Server_Card *tapped = put(players[0], "Test Bear");
    put(players[0], "Test Rally");
    GameEventStorage ges;
    players[0]->setCardAttrHelper(ges, 0, ZoneNames::TABLE, tapped->getId(), AttrTapped, "1");
    const auto result = issues({attack(bear, 0, 1)});
    ASSERT_EQ(result.size(), 1);
    EXPECT_EQ(result[0].playerId, 0);
    EXPECT_EQ(result[0].cardId, home->getId());
    EXPECT_TRUE(result[0].reason.contains("Test Rally"));
    EXPECT_TRUE(issues({}).isEmpty()); // nobody declared yet
    EXPECT_TRUE(issues({attack(bear, 0, 1), attack(home, 0, 1)}).isEmpty());
}

TEST_F(RestrictionTest, AttackCostIsAReminder)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    put(players[1], "Test Tax");
    const auto result = issues({attack(bear, 0, 1)});
    ASSERT_EQ(result.size(), 1);
    EXPECT_EQ(result[0].cardId, bear->getId());
    EXPECT_TRUE(result[0].reason.contains("pay {2} to attack with Test Bear"));
}

TEST_F(RestrictionTest, IgnoreDefenderProducesNothing)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    put(players[0], "Test Reach");
    EXPECT_TRUE(issues({attack(bear, 0, 1)}).isEmpty());
}

TEST_F(RestrictionTest, PresenceConditionGatesTheRestriction)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *cond = put(players[1], "Test Cond");
    // IsPresent$ Creature.YouCtrl: P1 controls no creature, so the static is off.
    EXPECT_TRUE(issues({attack(bear, 0, 1)}).isEmpty());
    put(players[1], "Test Bear");
    const auto result = issues({attack(bear, 0, 1)});
    ASSERT_EQ(result.size(), 1);
    EXPECT_EQ(result[0].cardId, bear->getId());
    EXPECT_TRUE(result[0].reason.contains("can't attack because of Test Cond"));
    Q_UNUSED(cond);
}

TEST_F(RestrictionTest, DefenderCtrlConditionIsJudgedForTheDefendingPlayerOfEachAttack)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *blocker = put(players[1], "Test Bear");
    put(players[0], "Test Defwall");
    // The defending player controls no enchantment: nothing is restricted, and nothing is left manual.
    EXPECT_TRUE(issues({attack(bear, 0, 1, {{1, blocker}})}, true).isEmpty());
    // Another player's enchantment is not the defender's.
    put(players[2], "Test Plain Ench");
    EXPECT_TRUE(issues({attack(bear, 0, 1, {{1, blocker}})}, true).isEmpty());
    put(players[1], "Test Plain Ench");
    const auto result = issues({attack(bear, 0, 1, {{1, blocker}})}, true);
    ASSERT_EQ(result.size(), 1);
    EXPECT_TRUE(result[0].reason.contains("can't block Test Bear because of Test Defwall"));
}

TEST_F(RestrictionTest, NamedConditionGatesCantBlockBy)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *blocker = put(players[1], "Test Bear");
    put(players[0], "Test Turnwall");
    // It is P0's turn (the controller's): the static applies.
    const auto result = issues({attack(bear, 0, 1, {{1, blocker}})}, true);
    ASSERT_EQ(result.size(), 1);
    EXPECT_TRUE(result[0].reason.contains("can't block Test Bear because of Test Turnwall"));
}

TEST_F(RestrictionTest, UnlessDefenderLetsAttackersPastADefenderWithTheLand)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    put(players[1], "Test Swamphold");
    const auto blocked = issues({attack(bear, 0, 1)});
    ASSERT_EQ(blocked.size(), 1);
    EXPECT_TRUE(blocked[0].reason.contains("can't attack because of Test Swamphold"));
    put(players[1], "Forest");
    EXPECT_TRUE(issues({attack(bear, 0, 1)}).isEmpty());
}

TEST_F(RestrictionTest, ConditionalStaticIsShownAsManual)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *cond = put(players[1], "Test Condx");
    const auto result = issues({attack(bear, 0, 1)});
    ASSERT_EQ(result.size(), 1); // never applied as a CantAttack on the bear, only flagged for the table
    EXPECT_EQ(result[0].cardId, cond->getId());
    EXPECT_TRUE(result[0].reason.contains("apply it by hand"));
}

TEST_F(RestrictionTest, UnknownKeywordGrantShowsAnIssue)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    put(players[0], "Test Gift");
    const auto result = issues({attack(bear, 0, 1)});
    ASSERT_EQ(result.size(), 1);
    EXPECT_EQ(result[0].cardId, bear->getId());
    EXPECT_TRUE(result[0].reason.contains("check its combat abilities by hand"));
}

TEST_F(RestrictionTest, AutomationOffIsSilent)
{
    startGame(false);
    Server_Card *bear = put(players[0], "Test Bear");
    put(players[1], "Test Moat");
    put(players[0], "Test Gift");
    EXPECT_TRUE(issues({attack(bear, 0, 1)}).isEmpty());
}

TEST_F(RestrictionTest, DeclaringShowsTheIssueAndForceStillWorks)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    put(players[1], "Test Moat");
    game->setActivePhase(5);
    for (const bool force : {false, true}) {
        Command_DeclareAttacker cmd;
        cmd.set_card_id(bear->getId());
        cmd.set_defender_player_id(1);
        cmd.set_force(force);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->cmdDeclareAttacker(cmd, rc, ges), Response::RespOk);
        ASSERT_EQ(game->getCombat().getAttacks().size(), 1);
        ASSERT_EQ(game->getCombat().getIssues().size(), 1);
        EXPECT_TRUE(game->getCombat().getIssues()[0].reason.contains("can't attack because of Test Moat"));
    }
    Command_ConfirmCombat confirm;
    ResponseContainer rc(0);
    GameEventStorage ges;
    EXPECT_EQ(players[0]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
    EXPECT_TRUE(game->getCombat().getAttackersConfirmed());
}

TEST_F(RestrictionTest, FaceDownSourceProducesNothing)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *moat = put(players[1], "Test Moat");
    ASSERT_EQ(issues({attack(bear, 0, 1)}).size(), 1);
    moat->setFaceDown(true);
    EXPECT_TRUE(issues({attack(bear, 0, 1)}).isEmpty());
}

TEST_F(RestrictionTest, ListIsCappedWithAMoreIssue)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    put(players[1], "Test Moat");
    QList<CombatAttack> attacks;
    for (int i = 0; i < 30; ++i) {
        attacks.append(attack(bear, 0, 1));
    }
    const auto result = issues(attacks);
    ASSERT_EQ(result.size(), COMBAT_RESTRICTION_ISSUE_CAP + 1);
    EXPECT_EQ(result.last().cardId, -1);
    EXPECT_TRUE(result.last().reason.startsWith("5 more"));
}

TEST_F(RestrictionTest, TargetYouOnlyTaxesAttacksOnControllerNotOthersOrPlaneswalkers)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    put(players[1], "Test Prison");
    Server_Card *walker = put(players[1], "Test Walker");

    // Attacking P1 (who controls Test Prison): taxed.
    const auto onController = issues({attack(bear, 0, 1)});
    ASSERT_EQ(onController.size(), 1);
    EXPECT_TRUE(onController[0].reason.contains("pay {2} to attack with Test Bear (Test Prison)"));

    // Attacking P2 (another opponent): not taxed.
    EXPECT_TRUE(issues({attack(bear, 0, 2)}).isEmpty());

    // Attacking P1's planeswalker: Target$ You only taxes attacking the player.
    CombatAttack onWalker = attack(bear, 0, 1);
    onWalker.defenderCardId = walker->getId();
    EXPECT_TRUE(issues({onWalker}).isEmpty());
}

TEST_F(RestrictionTest, TargetYouAndPlaneswalkerTaxesBoth)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    put(players[1], "Test Annex");
    Server_Card *walker = put(players[1], "Test Walker");

    // Attacking P1: taxed.
    ASSERT_EQ(issues({attack(bear, 0, 1)}).size(), 1);

    // Attacking P1's planeswalker: also taxed.
    CombatAttack onWalker = attack(bear, 0, 1);
    onWalker.defenderCardId = walker->getId();
    const auto walkerIssues = issues({onWalker});
    ASSERT_EQ(walkerIssues.size(), 1);
    EXPECT_TRUE(walkerIssues[0].reason.contains("pay {2} to attack with Test Bear (Test Annex)"));

    // Attacking P2: not taxed.
    EXPECT_TRUE(issues({attack(bear, 0, 2)}).isEmpty());
}

TEST_F(RestrictionTest, TargetJaceYouCtrlBlocksOnlyThatPlaneswalker)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    put(players[1], "Test Jace Guard");
    Server_Card *jaceWalker = put(players[1], "Test Jace Walker");
    Server_Card *plainWalker = put(players[1], "Test Walker");

    // Attacking P1's Jace planeswalker: blocked (Target$ Jace.YouCtrl).
    CombatAttack onJace = attack(bear, 0, 1);
    onJace.defenderCardId = jaceWalker->getId();
    const auto jaceIssues = issues({onJace});
    ASSERT_EQ(jaceIssues.size(), 1);
    EXPECT_TRUE(jaceIssues[0].reason.contains("Test Jace Guard"));

    // Attacking P1's non-Jace planeswalker: not blocked.
    CombatAttack onPlain = attack(bear, 0, 1);
    onPlain.defenderCardId = plainWalker->getId();
    EXPECT_TRUE(issues({onPlain}).isEmpty());

    // Attacking P1 directly: Target$ Jace.YouCtrl names no player, so not blocked.
    EXPECT_TRUE(issues({attack(bear, 0, 1)}).isEmpty());
}

TEST_F(RestrictionTest, TargetPlaneswalkerOppCtrlReadsFromTheAttackedPlaneswalkersController)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    put(players[1], "Test Opp Watch");
    Server_Card *theirWalker = put(players[1], "Test Walker"); // P1's own planeswalker: not an opponent's.
    Server_Card *otherWalker = put(players[2], "Test Walker"); // P2's planeswalker: an opponent of P1.

    CombatAttack onOwn = attack(bear, 0, 1);
    onOwn.defenderCardId = theirWalker->getId();
    EXPECT_TRUE(issues({onOwn}).isEmpty());

    CombatAttack onOpp = attack(bear, 0, 2);
    onOpp.defenderCardId = otherWalker->getId();
    const auto oppIssues = issues({onOpp});
    ASSERT_EQ(oppIssues.size(), 1);
    EXPECT_TRUE(oppIssues[0].reason.contains("Test Opp Watch"));
}

TEST_F(RestrictionTest, CantAttackTargetYouBlocksOnlyController)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    put(players[1], "Test Archon");

    const auto onController = issues({attack(bear, 0, 1)});
    ASSERT_EQ(onController.size(), 1);
    EXPECT_TRUE(onController[0].reason.contains("Test Bear can't attack because of Test Archon"));
    EXPECT_TRUE(issues({attack(bear, 0, 2)}).isEmpty());
}

TEST_F(RestrictionTest, CantAttackOwnerAndOwnersPlaneswalkersJudgedByController)
{
    startGame();
    // Xantcha is controlled by P0 but owned by P2.
    Server_Card *xantcha = put(players[0], "Test Xantcha");
    ASSERT_NE(xantcha, nullptr);
    xantcha->setOwnerPlayerId(2);
    Server_Card *own0 = put(players[0], "Test Walker");
    Server_Card *own1 = put(players[1], "Test Walker");
    Server_Card *own2 = put(players[2], "Test Walker");

    auto onWalker = [&](int player, Server_Card *walker) {
        CombatAttack a = attack(xantcha, 0, player);
        a.defenderCardId = walker->getId();
        return issues({a});
    };
    EXPECT_EQ(issues({attack(xantcha, 0, 2)}).size(), 1);
    EXPECT_TRUE(issues({attack(xantcha, 0, 1)}).isEmpty());
    EXPECT_EQ(onWalker(2, own2).size(), 1);
    EXPECT_TRUE(onWalker(1, own1).isEmpty());
    EXPECT_TRUE(onWalker(0, own0).isEmpty());
    // A walker owned by P2 but controlled by P1 is judged by its controller.
    own1->setOwnerPlayerId(2);
    EXPECT_TRUE(onWalker(1, own1).isEmpty());
}

TEST_F(RestrictionTest, HandSizeUnlimitedSuppressesCleanupNotice)
{
    startGame(true, true);
    Server_Player *p0 = players[0];
    Server_Player *p1 = players[1];
    put(p0, "Test Tower"); // Affected$ You | SetMaxHandSize$ Unlimited

    GameEventStorage ges;
    p0->drawCards(ges, 9);
    uis[0]->notices.clear();
    game->nextTurn();
    EXPECT_EQ(uis[0]->notices.count(Event_GameLogNotice::HAND_SIZE_EXCEEDED), 0);

    // P1 does NOT control Test Tower -> still gets HAND_SIZE_EXCEEDED with 9 cards.
    ASSERT_EQ(game->getActivePlayer(), p1->getPlayerId());
    p1->drawCards(ges, 9);
    uis[0]->notices.clear();
    game->nextTurn(true); // kept: the notice is what these tests check, the hold has its own test
    EXPECT_EQ(uis[0]->notices.count(Event_GameLogNotice::HAND_SIZE_EXCEEDED), 1);

    // Affected$ Player | SetMaxHandSize$ Unlimited suppresses notice for everyone.
    put(p0, "Test Global Library");
    Server_Player *p2 = players[2];
    ASSERT_EQ(game->getActivePlayer(), p2->getPlayerId());
    p2->drawCards(ges, 9);
    uis[0]->notices.clear();
    game->nextTurn();
    EXPECT_EQ(uis[0]->notices.count(Event_GameLogNotice::HAND_SIZE_EXCEEDED), 0);
}

TEST_F(RestrictionTest, HandSizeFixedAndRaiseAdjustCleanupThreshold)
{
    startGame(true, true);
    Server_Player *p0 = players[0];
    Server_Player *p1 = players[1];
    put(p0, "Test Small Hand"); // SetMaxHandSize$ 5 for P0
    put(p1, "Test Shrink");     // RaiseMaxHandSize$ -3 for P1's opponents (so P0 gets 5 - 3 = 2)

    GameEventStorage ges;
    p0->drawCards(ges, 3); // 3 > 2 -> exceeds effective max hand size of 2
    uis[0]->notices.clear();
    game->nextTurn(true); // kept: the notice is what these tests check, the hold has its own test
    EXPECT_EQ(uis[0]->notices.count(Event_GameLogNotice::HAND_SIZE_EXCEEDED), 1);

    // P1 is not affected by either static -> 6 cards (<= 7) is fine.
    ASSERT_EQ(game->getActivePlayer(), p1->getPlayerId());
    p1->drawCards(ges, 6);
    uis[0]->notices.clear();
    game->nextTurn();
    EXPECT_EQ(uis[0]->notices.count(Event_GameLogNotice::HAND_SIZE_EXCEEDED), 0);
}

TEST_F(RestrictionTest, UntapOtherPlayerParsesAndRefusesGates)
{
    using rules::UntapOtherStatic;
    EXPECT_TRUE(UntapOtherStatic::parse(rules::ScriptAbility::parse(QStringLiteral(
                                            "Mode$ UntapOtherPlayer | ValidCard$ Creature.YouCtrl,Land.YouCtrl")))
                    .isSupported());
    EXPECT_TRUE(
        UntapOtherStatic::parse(rules::ScriptAbility::parse(QStringLiteral(
                                    "Mode$ UntapOtherPlayer | ValidCard$ Permanent.YouCtrl | ValidPlayer$ Opponent")))
            .isSupported());
    // An IsPresent$ gate is read and measured in the untap step; one with a property the server can't read is refused.
    const UntapOtherStatic gated = UntapOtherStatic::parse(rules::ScriptAbility::parse(
        QStringLiteral("Mode$ UntapOtherPlayer | ValidCard$ Creature.YouCtrl | IsPresent$ Card.Self")));
    EXPECT_TRUE(gated.isSupported());
    EXPECT_TRUE(gated.condition.conditional);
    EXPECT_FALSE(UntapOtherStatic::parse(rules::ScriptAbility::parse(QStringLiteral(
                                             "Mode$ UntapOtherPlayer | ValidCard$ Creature.YouCtrl | IsPresent$ "
                                             "Card.NotAProperty")))
                     .isSupported());
    EXPECT_FALSE(
        UntapOtherStatic::parse(rules::ScriptAbility::parse(QStringLiteral(
                                    "Mode$ UntapOtherPlayer | ValidCard$ Creature.YouCtrl | EffectZone$ Command")))
            .isSupported());
    EXPECT_FALSE(UntapOtherStatic::parse(rules::ScriptAbility::parse(QStringLiteral(
                                             "Mode$ UntapOtherPlayer | ValidCard$ Creature.Unreadable+YouCtrl")))
                     .isSupported());
}

TEST_F(RestrictionTest, UntapOtherPlayerUntapsDuringAnothersTurn)
{
    startGame();
    Server_Card *muse = put(players[1], "Test Muse");
    Server_Card *mine = put(players[1], "Test Bear");
    // Neither the Muse's controller nor the active player on player 2's turn, so only the Muse could untap it.
    Server_Card *theirs = put(players[0], "Test Bear");
    Server_Card *rock = put(players[1], "Test Self Rock");
    Server_Card *gated = put(players[1], "Test Gated Muse");
    ASSERT_EQ(game->getActivePlayer(), 0);

    // #2013: the server now runs player 1's own untap step (CR 502.3), which untaps everything player 1 controls, so
    // tap the cards once that turn has started. Player 1's own turn is no longer a case the Muse can be seen in.
    game->nextTurn();
    ASSERT_EQ(game->getActivePlayer(), 1);
    for (Server_Card *c : {muse, mine, theirs, rock, gated}) {
        c->setTapped(true);
    }

    game->nextTurn(); // player 2's untap step: player 1's creatures and the self-untapper untap
    ASSERT_EQ(game->getActivePlayer(), 2);
    EXPECT_FALSE(muse->getTapped());
    EXPECT_FALSE(mine->getTapped());
    EXPECT_FALSE(rock->getTapped());
    EXPECT_TRUE(theirs->getTapped()); // not YouCtrl for the source
    EXPECT_TRUE(gated->getTapped());  // its IsPresent$ gate does not hold, so the line does nothing
}

TEST_F(RestrictionTest, UntapOtherPlayerFromAnEffectUntaps)
{
    startGame();
    // The host is put on the battlefield directly: adding it to the shared deck would reshuffle every other test's
    // draws.
    Server_Card *host = new Server_Card({QStringLiteral("Test Emblem Host"), QStringLiteral("emblemhost")},
                                        players[0]->newCardId(), 0, 0);
    zone(players[0], ZoneNames::TABLE)->insertCard(host, 0, 0);
    Server_Card *mine = put(players[0], "Test Bear");
    Server_Card *theirs = put(players[1], "Test Bear");
    game->nextTurn(); // player 1's turn has begun
    ASSERT_EQ(game->getActivePlayer(), 1);
    mine->setTapped(true);
    theirs->setTapped(true);

    // An emblem (a permanent Effect) hosting the untap-step static: it untaps player 0's permanents during each
    // other player's untap step.
    EffectStatic effect;
    effect.controllerId = players[0]->getPlayerId();
    effect.sourcePlayerId = players[0]->getPlayerId();
    effect.sourceCardId = host->getId();
    effect.statics = {"S1"};
    effect.duration = serverrules::Duration::permanent(); // an emblem: kept past the end of the turn
    const int effectId = game->addEffectStatic(effect);

    game->nextTurn(); // player 2's untap step
    ASSERT_EQ(game->getActivePlayer(), 2);
    EXPECT_FALSE(mine->getTapped());
    EXPECT_TRUE(theirs->getTapped());

    // Without the effect player 0's bear stays tapped through the next player's untap step.
    game->removeEffectStaticById(effectId);
    mine->setTapped(true);
    game->nextTurn(); // player 0's own untap step: untaps it for its owner, so tap it again on player 1's turn
    game->nextTurn();
    ASSERT_EQ(game->getActivePlayer(), 1);
    EXPECT_FALSE(mine->getTapped());
    mine->setTapped(true);
    game->nextTurn(); // player 2's untap step: no effect covers it now
    ASSERT_EQ(game->getActivePlayer(), 2);
    EXPECT_TRUE(mine->getTapped());
}

TEST_F(RestrictionTest, UntapOtherPlayerDoesNothingWithAutomationOff)
{
    startGame(false);
    Server_Card *muse = put(players[1], "Test Muse");
    muse->setTapped(true);
    game->nextTurn();
    game->nextTurn();
    ASSERT_EQ(game->getActivePlayer(), 2);
    EXPECT_TRUE(muse->getTapped());
}

// ---- COMBAT-RESTRICT-2: `Mode$ CantAttack,CantBlock` (+ CantBeActivated) ----

TEST_F(RestrictionTest, CombinedCantAttackCantBlockFlagsBothSides)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear");
    Server_Card *theirs = put(players[1], "Test Bear");
    put(players[1], "Test Stasis"); // P1's static: P0's creatures can't attack or block
    const auto attacking = issues({attack(mine, 0, 1)});
    ASSERT_EQ(attacking.size(), 1);
    EXPECT_EQ(attacking[0].cardId, mine->getId());
    EXPECT_TRUE(attacking[0].reason.contains("can't attack"));
    // P1's own creature is not OppCtrl for P1's static; P0's creature blocking P1's attacker is flagged.
    EXPECT_TRUE(issues({attack(theirs, 1, 0)}).isEmpty());
    const auto blocking = issues({attack(theirs, 1, 0, {{0, mine}})});
    ASSERT_EQ(blocking.size(), 1);
    EXPECT_EQ(blocking[0].playerId, 0);
    EXPECT_EQ(blocking[0].cardId, mine->getId());
    EXPECT_TRUE(blocking[0].reason.contains("can't block"));
}

TEST_F(RestrictionTest, CombinedModeWithCantBeActivatedStillAppliesCombatPart)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear");
    Server_Card *theirs = put(players[1], "Test Bear");
    put(players[1], "Test Shackle");
    EXPECT_EQ(issues({attack(mine, 0, 1)}).size(), 1);
    EXPECT_EQ(issues({attack(theirs, 1, 0, {{0, mine}})}).size(), 1);
}

TEST_F(RestrictionTest, CombinedModeAutomationOffIsSilent)
{
    startGame(false);
    Server_Card *mine = put(players[0], "Test Bear");
    put(players[1], "Test Stasis");
    EXPECT_TRUE(issues({attack(mine, 0, 1)}).isEmpty());
}

namespace
{
/// Adds the real Forge script at @p file (relative to FORGE_CARDSFOLDER) to @p library; false when unset.
bool addReal(rules::CardScriptLibrary &library, const QString &key, const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    if (folder.isEmpty() || !f.open(QIODevice::ReadOnly)) {
        return false;
    }
    library.addScript(key, QString::fromUtf8(f.readAll()));
    return true;
}
} // namespace

// CANT-BLOCK-BY: real Forge scripts. `powerLTX` reads the attacker's own current power (SVar X = Count$CardPower).
TEST_F(RestrictionTest, RealCantBlockByPowerLessThanOwnPower)
{
    if (!addReal(server.library, "wurm", "b/battering_wurm.txt")) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    Server_Card *wurm = put(players[0], "Battering Wurm"); // 4/3
    Server_Card *bear = put(players[1], "Test Bear");      // 2/2: power 2 < 4, can't block
    Server_Card *archon = put(players[1], "Test Archon");  // 5/6: can block
    ASSERT_NE(wurm, nullptr);
    const auto result = issues({attack(wurm, 0, 2, {{1, bear}})});
    ASSERT_EQ(result.size(), 1);
    EXPECT_EQ(result[0].cardId, bear->getId());
    EXPECT_EQ(result[0].reason, "Test Bear can't block Battering Wurm because of Battering Wurm");
    EXPECT_TRUE(issues({attack(wurm, 0, 2, {{1, archon}})}).isEmpty());
    EXPECT_TRUE(issues({attack(wurm, 0, 2)}).isEmpty());
}

TEST_F(RestrictionTest, RealCantBlockByPowerLessThanOwnPowerAutomationOffIsSilent)
{
    if (!addReal(server.library, "wurm", "b/battering_wurm.txt")) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame(false);
    Server_Card *wurm = put(players[0], "Battering Wurm");
    Server_Card *bear = put(players[1], "Test Bear");
    EXPECT_TRUE(issues({attack(wurm, 0, 1, {{1, bear}})}).isEmpty());
}

TEST_F(RestrictionTest, RealCantBlockByUsesTheYVariableToo)
{
    if (!addReal(server.library, "gnarlid", "a/aura_gnarlid.txt")) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    Server_Card *gnarlid = put(players[0], "Aura Gnarlid"); // 2/2
    Server_Card *glimmer = put(players[1], "Test Glimmer"); // 1/1 < 2
    Server_Card *bear = put(players[1], "Test Bear");       // 2/2 not less
    ASSERT_NE(gnarlid, nullptr);
    const auto result = issues({attack(gnarlid, 0, 1, {{1, glimmer}, {1, bear}})});
    ASSERT_EQ(result.size(), 1);
    EXPECT_EQ(result[0].cardId, glimmer->getId());
}

TEST_F(RestrictionTest, RealCantBlockBySubtypeBlocker)
{
    if (!addReal(server.library, "loner", "c/cynical_loner.txt")) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    Server_Card *loner = put(players[0], "Cynical Loner");
    Server_Card *glimmer = put(players[1], "Test Glimmer");
    Server_Card *bear = put(players[1], "Test Bear");
    const auto result = issues({attack(loner, 0, 1, {{1, glimmer}, {1, bear}})});
    ASSERT_EQ(result.size(), 1);
    EXPECT_EQ(result[0].cardId, glimmer->getId());
}

TEST_F(RestrictionTest, RealUnlessDefenderCardFollowsTheDefendersIsland)
{
    if (!addReal(server.library, "galleon", "a/armored_galleon.txt")) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    Server_Card *galleon = put(players[0], "Armored Galleon");
    ASSERT_NE(galleon, nullptr);
    EXPECT_EQ(issues({attack(galleon, 0, 1)}).size(), 1);
    EXPECT_EQ(issues({attack(galleon, 0, 1)})[0].reason, "Armored Galleon can't attack because of Armored Galleon");
}

TEST_F(RestrictionTest, RealUnlessDefenderCardAutomationOffIsSilent)
{
    if (!addReal(server.library, "galleon", "a/armored_galleon.txt")) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame(false);
    Server_Card *galleon = put(players[0], "Armored Galleon");
    EXPECT_TRUE(issues({attack(galleon, 0, 1)}).isEmpty());
}

TEST_F(RestrictionTest, CanAttackDefenderLetsADefenderDeclare)
{
    startGame();
    Server_Card *wall = put(players[0], "Test Wall");
    game->setActivePhase(5);
    Command_DeclareAttacker cmd;
    cmd.set_card_id(wall->getId());
    cmd.set_defender_player_id(1);
    ResponseContainer rc(0);
    GameEventStorage ges;
    EXPECT_NE(players[0]->cmdDeclareAttacker(cmd, rc, ges), Response::RespOk); // defender: refused
    Server_Card *reach = put(players[0], "Test Reach");
    ASSERT_NE(reach, nullptr);
    ResponseContainer rc2(0);
    GameEventStorage ges2;
    EXPECT_EQ(players[0]->cmdDeclareAttacker(cmd, rc2, ges2), Response::RespOk);
    // Undo: the static leaving the battlefield restores the refusal.
    CardToMove move;
    move.set_card_id(reach->getId());
    GameEventStorage ges3;
    ASSERT_EQ(players[0]->moveCard(ges3, zone(players[0], ZoneNames::TABLE), {&move},
                                   zone(players[0], ZoneNames::GRAVE), 0, 0),
              Response::RespOk);
    Server_Card *wall2 = put(players[0], "Test Wall");
    ASSERT_NE(wall2, nullptr);
    cmd.set_card_id(wall2->getId());
    ResponseContainer rc3(0);
    GameEventStorage ges4;
    EXPECT_NE(players[0]->cmdDeclareAttacker(cmd, rc3, ges4), Response::RespOk);
}

TEST_F(RestrictionTest, UnlessDefenderNegatedMonarchAndFewerCreaturesHold)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");

    // !controlsForest: allowed when P1 has no Forest, blocked once P1 controls one.
    Server_Card *negSwamp = put(players[1], "Test NegSwamp");
    EXPECT_TRUE(issues({attack(bear, 0, 1)}).isEmpty());
    put(players[1], "Forest");
    EXPECT_EQ(issues({attack(bear, 0, 1)}).size(), 1);
    CardToMove move;
    move.set_card_id(negSwamp->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[1]->moveCard(ges, zone(players[1], ZoneNames::TABLE), {&move}, zone(players[1], ZoneNames::GRAVE),
                                   0, 0),
              Response::RespOk);

    // hasFewerCreaturesInPlayThanYou: P1 controls Test Swarm (0 creatures), P0 has 1 bear -> blocked (0 < 1? wait:
    // defender P1 has 0 < controller P1? Wait: controller is P1!) Put Swarm under P0 so controller=P0 (2 creatures) vs
    // defender=P1 (0 creatures): 0 < 2 -> allowed; give P1 2 creatures -> blocked.
    put(players[0], "Test Bear");
    Server_Card *swarm = put(players[0], "Test Swarm");
    EXPECT_TRUE(issues({attack(bear, 0, 1)}).isEmpty());
    put(players[1], "Test Bear");
    put(players[1], "Test Bear");
    EXPECT_EQ(issues({attack(bear, 0, 1)}).size(), 1);
    move.set_card_id(swarm->getId());
    ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::TABLE), {&move}, zone(players[0], ZoneNames::GRAVE),
                                   0, 0),
              Response::RespOk);

    // isMonarch,IsPoisoned: blocked until defender becomes Monarch.
    put(players[1], "Test Crown");
    EXPECT_EQ(issues({attack(bear, 0, 1)}).size(), 1);
    GameEventStorage monarchGes;
    game->setDesignationHolder(Command_SetDesignation::MONARCH, 1, monarchGes);
    EXPECT_TRUE(issues({attack(bear, 0, 1)}).isEmpty());
}

TEST_F(RestrictionTest, ConditionalCanAttackDefenderFollowsIsPresent)
{
    startGame();
    Server_Card *wall = put(players[0], "Test Wall");
    put(players[0], "Test CondReach");
    game->setActivePhase(5);
    Command_DeclareAttacker cmd;
    cmd.set_card_id(wall->getId());
    cmd.set_defender_player_id(1);
    ResponseContainer rc(0);
    GameEventStorage ges;
    EXPECT_NE(players[0]->cmdDeclareAttacker(cmd, rc, ges), Response::RespOk); // no artifact yet

    put(players[0], "Test Small Hand"); // Artifact
    ResponseContainer rc2(0);
    GameEventStorage ges2;
    EXPECT_EQ(players[0]->cmdDeclareAttacker(cmd, rc2, ges2), Response::RespOk);
}

TEST_F(RestrictionTest, NamedSelectorsLimitWhoCantAttackOrBlock)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *glimmer = put(players[0], "Test Glimmer");
    put(players[1], "Test Lobster Ban");
    EXPECT_EQ(issues({attack(bear, 0, 1)}).size(), 1);
    EXPECT_TRUE(issues({attack(glimmer, 0, 1)}).isEmpty());
    put(players[2], "Test Legion");
    EXPECT_EQ(issues({attack(glimmer, 0, 1)}).size(), 1);
}

// CR 707.2: a copy has the copied card's name, whatever title that printing carries, and not its own.
TEST_F(RestrictionTest, NamedSelectorsReadTheNameACopyHas)
{
    server.library.addEdition("1 C Test Bear @Some Artist ${\"flavorName\": \"Test Cub\"}\n");
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *glimmer = put(players[0], "Test Glimmer");
    bear->setCopyOf("Test Glimmer");
    glimmer->setCopyOf("Test Cub");
    put(players[1], "Test Lobster Ban");
    EXPECT_TRUE(issues({attack(bear, 0, 1)}).isEmpty());
    EXPECT_EQ(issues({attack(glimmer, 0, 1)}).size(), 1);
}

TEST_F(RestrictionTest, EnchantedByYourAuraNeedsTheControllersAura)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    put(players[1], "Test Aura Ward");
    EXPECT_TRUE(issues({attack(bear, 0, 1)}).isEmpty());
    Server_Card *leash = put(players[1], "Test Leash");
    leash->setParentCard(bear);
    EXPECT_EQ(issues({attack(bear, 0, 1)}).size(), 1);
}

TEST_F(RestrictionTest, PowerAboveTheControllersHandSizeCantAttack)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    put(players[1], "Test Bridge");
    EXPECT_EQ(issues({attack(bear, 0, 1)}).size(), 1);
    put(players[1], "Test Bear", ZoneNames::HAND);
    put(players[1], "Test Glimmer", ZoneNames::HAND);
    EXPECT_TRUE(issues({attack(bear, 0, 1)}).isEmpty());
}

TEST_F(RestrictionTest, MonarchAndHandGatesApplyOnlyWhileTheyHold)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    put(players[1], "Test Queen");
    put(players[1], "Test Mindful");
    EXPECT_EQ(issues({attack(bear, 0, 1)}).size(), 1); // empty hand; no monarch yet
    GameEventStorage ges;
    game->setDesignationHolder(Command_SetDesignation::MONARCH, players[1]->getPlayerId(), ges);
    EXPECT_EQ(issues({attack(bear, 0, 1)}).size(), 2);
    put(players[1], "Test Glimmer", ZoneNames::HAND);
    EXPECT_EQ(issues({attack(bear, 0, 1)}).size(), 1);
}

TEST_F(RestrictionTest, DefenderGraveyardSizeLetsTheAttackerThrough)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    put(players[0], "Test Gargoyle");
    EXPECT_EQ(issues({attack(bear, 0, 1)}).size(), 1);
    put(players[1], "Forest", ZoneNames::GRAVE);
    put(players[1], "Forest", ZoneNames::GRAVE);
    EXPECT_TRUE(issues({attack(bear, 0, 1)}).isEmpty());
}

// ---- W12-CANTATTACK: `Target$ Player.attackedBySourceThisTurn` (Bloodthirster) ----

TEST_F(RestrictionTest, TargetAttackedBySourceThisTurnFlagsOnlyARepeatAttackOnTheSamePlayer)
{
    startGame();
    Server_Card *biter = put(players[0], "Test Self Bite");
    game->setActivePhase(5);
    Command_DeclareAttacker declare;
    declare.set_card_id(biter->getId());
    declare.set_defender_player_id(1);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdDeclareAttacker(declare, rc, ges), Response::RespOk);

    EXPECT_EQ(issues({attack(biter, 0, 1)}).size(), 1);
    EXPECT_TRUE(issues({attack(biter, 0, 2)}).isEmpty());

    // Undeclaring stands the "already attacked" memory down for that player.
    Command_DeclareAttacker remove;
    remove.set_card_id(biter->getId());
    remove.set_remove(true);
    ASSERT_EQ(players[0]->cmdDeclareAttacker(remove, rc, ges), Response::RespOk);
    EXPECT_TRUE(issues({attack(biter, 0, 1)}).isEmpty());
}

TEST_F(RestrictionTest, CantBlockByReadsTheBlockersManaValueParity)
{
    startGame();
    Server_Card *attacker = put(players[0], "Test Bear");
    Server_Card *odd = put(players[1], "Test Wall");  // mana value 1
    Server_Card *even = put(players[1], "Test Bear"); // mana value 2
    put(players[0], "Test Even Ward");
    EXPECT_TRUE(issues({attack(attacker, 0, 1, {{1, odd}})}).isEmpty());
    const auto blocked = issues({attack(attacker, 0, 1, {{1, even}})});
    ASSERT_EQ(blocked.size(), 1);
    EXPECT_TRUE(blocked[0].reason.contains("Test Even Ward"));
}

// ---- DECLARES-COMBAT: `DeclaresAttackers$` / `DeclaresBlockers$` controller overrides ----

TEST_F(RestrictionTest, DeclaresCombatReadsPlayerSelectorsAndDeclarers)
{
    using rules::DeclaresCombat;
    const auto parse = [](const char *line) {
        return DeclaresCombat::parse(rules::ScriptAbility::parse(QString::fromLatin1(line)));
    };
    EXPECT_TRUE(
        parse("Mode$ Continuous | Affected$ Player | DeclaresAttackers$ You | DeclaresBlockers$ AttackingPlayer")
            .isSupported());
    EXPECT_TRUE(parse("Mode$ Continuous | Affected$ Player.Opponent | DeclaresBlockers$ You").isSupported());
    // Only player selectors and known declarers are read.
    EXPECT_FALSE(parse("Mode$ Continuous | Affected$ Creature | DeclaresBlockers$ You").isSupported());
    EXPECT_FALSE(parse("Mode$ Continuous | Affected$ Player | DeclaresBlockers$ Opponent").isSupported());
    EXPECT_FALSE(parse("Mode$ Continuous | Affected$ Player | DeclaresBlockers$ You | Target$ You").isSupported());
    EXPECT_FALSE(parse("Mode$ CantAttack | ValidCard$ Creature").present);
}

TEST_F(RestrictionTest, DeclaresCombatStaticHasNoSupportVeto)
{
    const rules::CardFace face;
    const QStringList reasons = rules::checkStaticLine(
        face,
        rules::ScriptAbility::parse(QStringLiteral("Mode$ Continuous | Affected$ Player | DeclaresBlockers$ You")));
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(",").toStdString();
}

TEST_F(RestrictionTest, DeclaresAttackersMovesTheDeclarationToTheStaticsController)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    put(players[1], "Test Warlord");
    game->setActivePhase(5);
    Command_DeclareAttacker cmd;
    cmd.set_card_id(bear->getId());
    cmd.set_defender_player_id(1);
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_NE(players[0]->cmdDeclareAttacker(cmd, rc, ges), Response::RespOk)
            << "the Warlord's controller declares for the active player";
    }
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(players[1]->cmdDeclareAttacker(cmd, rc, ges), Response::RespOk);
    }
    ASSERT_EQ(game->getCombat().getAttacks().size(), 1);
    EXPECT_EQ(game->getCombat().getAttacks()[0].attackerPlayerId, 0);
    EXPECT_EQ(game->getCombat().getAttacks()[0].attackerCardId, bear->getId());
}

TEST_F(RestrictionTest, DeclaresBlockersMovesTheBlockAndConfirmationToTheAttackingPlayer)
{
    startGame();
    Server_Card *attacker = put(players[0], "Test Bear");
    Server_Card *blocker = put(players[1], "Test Bear");
    put(players[0], "Test Plans"); // the attacking player chooses how each creature blocks
    game->setActivePhase(5);
    {
        Command_DeclareAttacker cmd;
        cmd.set_card_id(attacker->getId());
        cmd.set_defender_player_id(1);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdDeclareAttacker(cmd, rc, ges), Response::RespOk);
    }
    {
        Command_ConfirmCombat cmd;
        cmd.set_step(Command_ConfirmCombat::ATTACKERS);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdConfirmCombat(cmd, rc, ges), Response::RespOk);
    }
    game->setActivePhase(6);
    Command_DeclareBlocker block;
    block.set_card_id(blocker->getId());
    block.set_attacker_player_id(0);
    block.set_attacker_card_id(attacker->getId());
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_NE(players[1]->cmdDeclareBlocker(block, rc, ges), Response::RespOk)
            << "the defending player no longer declares their own blocks";
    }
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->cmdDeclareBlocker(block, rc, ges), Response::RespOk);
    }
    ASSERT_EQ(game->getCombat().blockedAttackCount(1, blocker->getId()), 1);
    {
        Command_ConfirmCombat cmd;
        cmd.set_step(Command_ConfirmCombat::BLOCKERS);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->cmdConfirmCombat(cmd, rc, ges), Response::RespOk);
    }
    EXPECT_TRUE(game->getCombat().getBlockConfirmedBy().contains(1));
}
