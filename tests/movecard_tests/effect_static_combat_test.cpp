/** @file effect_static_combat_test.cpp
 *  @brief Combat statics granted by an Effect: `EffectSource`, "can attack despite defender" and "attacks you
 *         if able". Made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat_restrictions.h"
#include "game/server_counter.h"
#include "game/server_effect_statics.h"
#include "game/server_game.h"
#include "game/server_keyword_statics.h"
#include "game/server_play_permissions.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QDir>
#include <QFile>
#include <QProcessEnvironment>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_play_state.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_playerproperties.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/land_play_static.h>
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
    {"taunt", "Name:Test Taunt\nManaCost:1 R\nTypes:Instant\nA:SP$ Effect | ValidTgts$ Creature | RememberObjects$ "
              "Targeted | StaticAbilities$ Lure\n"
              "SVar:Lure:Mode$ MustAttack | ValidCreature$ Creature.IsRemembered | MustAttack$ You\n"},
    {"brace", "Name:Test Brace\nManaCost:1 W\nTypes:Instant\nA:SP$ Effect | ValidTgts$ Creature | RememberObjects$ "
              "Targeted | StaticAbilities$ Stand\n"
              "SVar:Stand:Mode$ CanAttackDefender | ValidCard$ Creature.IsRemembered\n"},
    {"sled", "Name:Test Sled\nManaCost:2\nTypes:Artifact Creature Construct\nPT:2/2\nA:AB$ Effect | Cost$ 1 | "
             "StaticAbilities$ Dodge\n"
             "SVar:Dodge:Mode$ CantBlockBy | ValidAttacker$ Creature.EffectSource\n"},
    {"rally", "Name:Test Rally\nManaCost:1 R\nTypes:Instant\nA:SP$ Effect | ValidTgts$ Creature | RememberObjects$ "
              "Targeted | StaticAbilities$ Lure,Stand | Duration$ UntilEndOfCombat\n"
              "SVar:Lure:Mode$ MustAttack | ValidCreature$ Creature.IsRemembered\n"
              "SVar:Stand:Mode$ CanAttackDefender | ValidCard$ Creature.IsRemembered\n"},
    {"mark", "Name:Test Mark\nManaCost:G\nTypes:Instant\nA:SP$ Effect | ValidTgts$ Creature | TargetMin$ 0 | "
             "TargetMax$ 1 | RememberObjects$ Targeted | ForgetOnMoved$ Battlefield | StaticAbilities$ DodgeTarget\n"
             "SVar:DodgeTarget:Mode$ CantBlockBy | ValidAttacker$ Card.IsRemembered\n"},
    {"wall", "Name:Test Wall\nManaCost:1\nTypes:Creature Wall\nPT:0/4\nK:Defender\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"fogger", "Name:Test Fogger\nManaCost:2\nTypes:Artifact Creature Construct\nPT:2/2\nA:AB$ Effect | Cost$ 1 | "
               "StaticAbilities$ Fog,Quiet\n"
               "SVar:Fog:Mode$ CantAttack | ValidCard$ Creature.OppCtrl | UnlessDefender$ controlsForest\n"
               "SVar:Quiet:Mode$ CantAttack | ValidCard$ Creature.OppCtrl | IsPresent$ Creature.YouCtrl | "
               "PresentCompare$ GE3\n"},
    // R5a: Effect-hosted `AffectedZone$ Stack` grants and an untap hold.
    {"cascader", "Name:Test Cascader\nManaCost:1\nTypes:Instant\nA:SP$ Effect | StaticAbilities$ GrantCascade | "
                 "Duration$ EOT\nSVar:GrantCascade:Mode$ Continuous | Affected$ Card.YouCtrl | AffectedZone$ Stack | "
                 "AddKeyword$ Cascade\n"},
    {"affinity", "Name:Test Affinity\nManaCost:1\nTypes:Instant\nA:SP$ Effect | StaticAbilities$ GrantAffinity | "
                 "Duration$ EOT\nSVar:GrantAffinity:Mode$ Continuous | Affected$ Card.YouCtrl | AffectedZone$ Stack | "
                 "AddKeyword$ Affinity:Artifact\n"},
    {"stormer", "Name:Test Stormer\nManaCost:1\nTypes:Instant\nA:SP$ Effect | StaticAbilities$ GrantStorm | "
                "Duration$ EOT\nSVar:GrantStorm:Mode$ Continuous | Affected$ Instant.YouCtrl,Sorcery.YouCtrl | "
                "AffectedZone$ Stack | AddKeyword$ Storm\n"},
    {"tapper", "Name:Test Tapper\nManaCost:1\nTypes:Instant\nA:SP$ Effect | ValidTgts$ Opponent | RememberObjects$ "
               "Targeted | StaticAbilities$ Hold | Duration$ UntilYourNextTurn\n"
               "SVar:Hold:Mode$ Continuous | AffectedZone$ Battlefield | Affected$ Creature.RememberedPlayerCtrl | "
               "AddHiddenKeyword$ This card doesn't untap during your next untap step.\n"},
    {"gizmo", "Name:Test Gizmo\nManaCost:0\nTypes:Artifact\n"},
    {"cantrip", "Name:Test Cantrip\nManaCost:2\nTypes:Instant\nA:SP$ GainLife | LifeAmount$ 1\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Taunt",  "Test Brace", "Test Rally",    "Test Sled",     "Test Wall",    "Test Wall",
          "Test Bear",   "Test Bear",  "Test Bear",     "Test Bear",     "Test Bear",    "Test Bear",
          "Test Fogger", "Forest",     "Test Cascader", "Test Affinity", "Test Stormer", "Test Tapper",
          "Test Gizmo",  "Test Gizmo", "Test Cantrip",  "Test Cantrip",  "Test Cantrip", "Test Mark",
          "Test Mark"}) {
        deck.addCard(name, "main");
    }
    return deck.writeToString_Native().toStdString();
}

class EffectStaticCombatTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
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

    void startGame()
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
                          .automateCardEffects = true};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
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

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                const QList<Server_Card *> before = to->getCards();
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                for (Server_Card *card : to->getCards()) {
                    if (!before.contains(card)) {
                        if (qstrcmp(zone, ZoneNames::TABLE) == 0) {
                            card->setSummoningSick(false);
                        }
                        return card;
                    }
                }
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_ArrowTarget *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        if (const auto *card = dynamic_cast<Server_Card *>(target)) {
            cmd.set_target_player_id(card->getZone()->getPlayer()->getPlayerId());
            cmd.set_target_zone(card->getZone()->getName().toStdString());
            cmd.set_target_card_id(card->getId());
        } else {
            cmd.set_target_player_id(dynamic_cast<Server_Player *>(target)->getPlayerId());
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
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

    /// Pays @p spell's cost with no mana sources; true when the payment completed (the cost was reduced to nothing).
    static bool payFree(Server_Player *player, Server_Card *spell)
    {
        Command_PayCost cmd;
        cmd.set_card_id(spell->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode code = player->cmdPayCost(cmd, rc, ges);
        auto *response = dynamic_cast<Response_PayCost *>(rc.getResponseExtension());
        return code == Response::RespOk && response && response->paid();
    }

    /// A client's move of @p card from @p from to @p to, its events sent: cast triggers come from those events.
    Response::ResponseCode moveCardCmd(Server_Player *player, Server_Card *card, const char *from, const char *to)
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
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    /// A real cast of @p name from hand: the spell goes to the stack and its cast triggers are offered.
    Server_Card *castSpell(Server_Player *player, const QString &name)
    {
        Server_Card *card = nullptr;
        for (Server_Card *candidate : player->getZones().value(ZoneNames::HAND)->getCards()) {
            if (candidate->getName() == name) {
                card = candidate;
            }
        }
        if (!card) {
            ADD_FAILURE() << "no " << name.toStdString() << " in hand";
            return nullptr;
        }
        EXPECT_EQ(moveCardCmd(player, card, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
        return card;
    }
};

} // namespace

TEST_F(EffectStaticCombatTest, SupportCheck)
{
    const QMap<QString, QString> svars{
        {"Dodge", "Mode$ CantBlockBy | ValidAttacker$ Creature.EffectSource"},
        {"Stand", "Mode$ CanAttackDefender | ValidCard$ Creature.YouCtrl"},
        {"Lure", "Mode$ MustAttack | ValidCreature$ Creature.OppCtrl | MustAttack$ You"},
        {"Chosen", "Mode$ MustAttack | ValidCreature$ Creature.OppCtrl | MustAttack$ ChosenPlayer"},
        {"Other", "Mode$ MustAttack | ValidCreature$ Creature.OppCtrl | MustAttack$ Opponent.lifeEQX"}};
    for (const char *name : {"Dodge", "Stand", "Lure", "Chosen"}) {
        const rules::ScriptAbility link =
            rules::ScriptAbility::parse(QStringLiteral("DB$ Effect | StaticAbilities$ ") + name);
        EXPECT_TRUE(rules::EffectStaticSpec::parse(link, svars).supported()) << name;
    }
    const rules::ScriptAbility other = rules::ScriptAbility::parse("DB$ Effect | StaticAbilities$ Other");
    EXPECT_FALSE(rules::EffectStaticSpec::parse(other, svars).supported());
}

TEST_F(EffectStaticCombatTest, GrantedMustAttackYouFlagsStayingHomeUntilTurnEnds)
{
    startGame();
    game->setActivePlayer(1); // before the effect: a turn change ends it
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *other = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Taunt", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, theirs), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    CombatAttack attack;
    attack.attackerPlayerId = 1;
    attack.attackerCardId = other->getId();
    attack.defenderPlayerId = 0;
    EXPECT_FALSE(combatRestrictionIssues(game, server.library, {attack}, false).isEmpty());
    attack.attackerCardId = theirs->getId();
    EXPECT_TRUE(combatRestrictionIssues(game, server.library, {attack}, false).isEmpty());
    attack.defenderCardId = other->getId(); // not "you": a planeswalker or battle
    EXPECT_FALSE(combatRestrictionIssues(game, server.library, {attack}, false).isEmpty());
    game->setActivePlayer(0);
    game->setActivePlayer(1);
    EXPECT_TRUE(combatRestrictionIssues(game, server.library, {attack}, false).isEmpty());
}

TEST_F(EffectStaticCombatTest, GrantedCanAttackDespiteDefender)
{
    startGame();
    Server_Card *wall = put(players[0], "Test Wall", ZoneNames::TABLE);
    Server_Card *otherWall = put(players[0], "Test Wall", ZoneNames::TABLE);
    EXPECT_FALSE(combatIgnoresDefender(game, server.library, wall, 0));
    Server_Card *spell = put(players[0], "Test Brace", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, wall), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_TRUE(combatIgnoresDefender(game, server.library, wall, 0));
    EXPECT_FALSE(combatIgnoresDefender(game, server.library, otherWall, 0));
}

TEST_F(EffectStaticCombatTest, EffectSourceIsTheCardThatMadeTheEffect)
{
    startGame();
    Server_Card *sled = put(players[0], "Test Sled", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *blocker = put(players[1], "Test Bear", ZoneNames::TABLE);
    EffectStatic entry;
    entry.controllerId = 0;
    entry.sourcePlayerId = 0;
    entry.sourceCardId = sled->getId();
    entry.statics = {"Dodge"};
    game->addEffectStatic(entry);
    CombatAttack attack;
    attack.attackerPlayerId = 0;
    attack.attackerCardId = sled->getId();
    attack.defenderPlayerId = 1;
    attack.blockers.append({1, blocker->getId()});
    EXPECT_FALSE(combatRestrictionIssues(game, server.library, {attack}, true).isEmpty());
    attack.attackerCardId = bear->getId();
    EXPECT_TRUE(combatRestrictionIssues(game, server.library, {attack}, true).isEmpty());
}

TEST_F(EffectStaticCombatTest, RememberedAttackerCantBeBlockedByAnEffectHostedStatic)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *other = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *blocker = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Mark", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    CombatAttack attack;
    attack.attackerPlayerId = 0;
    attack.attackerCardId = bear->getId();
    attack.defenderPlayerId = 1;
    attack.blockers.append({1, blocker->getId()});
    const QList<CombatIssue> blocked = combatRestrictionIssues(game, server.library, {attack}, true);
    ASSERT_FALSE(blocked.isEmpty());
    EXPECT_TRUE(blocked.first().reason.contains(QStringLiteral("can't block Test Bear")));
    attack.attackerCardId = other->getId();
    EXPECT_TRUE(combatRestrictionIssues(game, server.library, {attack}, true).isEmpty())
        << "a creature the effect does not remember can still be blocked";
}

TEST_F(EffectStaticCombatTest, ConditionAndUnlessClauseAreReadForAnEffectHostedRestriction)
{
    const QMap<QString, QString> svars{
        {"Fog", "Mode$ CantAttack | ValidCard$ Creature.OppCtrl | UnlessDefender$ controlsForest"},
        {"Quiet", "Mode$ CantAttack | ValidCard$ Creature.OppCtrl | IsPresent$ Creature.YouCtrl | PresentCompare$ GE3"},
        {"Mine", "Mode$ CantAttack | ValidCard$ Creature.OppCtrl | IsPresent$ Creature.Self"},
        {"Held", "Mode$ CantAttack | ValidCard$ Creature.OppCtrl | UnlessDefender$ controlsCreature.IsRemembered"}};
    for (const char *name : {"Fog", "Quiet"}) {
        const rules::ScriptAbility link =
            rules::ScriptAbility::parse(QStringLiteral("DB$ Effect | StaticAbilities$ ") + name);
        EXPECT_TRUE(rules::EffectStaticSpec::parse(link, svars).supported()) << name;
    }
    for (const char *name : {"Mine"}) {
        const rules::ScriptAbility link =
            rules::ScriptAbility::parse(QStringLiteral("DB$ Effect | StaticAbilities$ ") + name);
        EXPECT_FALSE(rules::EffectStaticSpec::parse(link, svars).supported()) << name;
    }

    startGame();
    game->setActivePlayer(1); // before the effect: a turn change ends it
    Server_Card *fogger = put(players[0], "Test Fogger", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    EffectStatic entry;
    entry.controllerId = 0;
    entry.sourcePlayerId = 0;
    entry.sourceCardId = fogger->getId();
    entry.statics = {"Fog"};
    game->addEffectStatic(entry);
    CombatAttack attack;
    attack.attackerPlayerId = 1;
    attack.attackerCardId = bear->getId();
    attack.defenderPlayerId = 0;
    EXPECT_FALSE(combatRestrictionIssues(game, server.library, {attack}, false).isEmpty());
    put(players[0], "Forest", ZoneNames::TABLE); // the defender controls a Forest: the clause lets the attack through
    EXPECT_TRUE(combatRestrictionIssues(game, server.library, {attack}, false).isEmpty());
}

TEST_F(EffectStaticCombatTest, BothStaticsOfAnEndOfCombatEffectLapseWithTheCombat)
{
    startGame();
    Server_Card *wall = put(players[0], "Test Wall", ZoneNames::TABLE);
    // {phase it is cast in, phases it lasts through, phase that ends it}
    const QList<std::tuple<int, QList<int>, int>> runs{
        {4, {5, 6, 7, 8}, 9}, // cast at the beginning of combat
        {3, {4, 5, 8}, 9},    // cast before combat: lasts through the next one
        {5, {6, 8}, 4},       // an extra combat follows
        {4, {}, 9},           // no attack at all
    };
    for (const auto &[castIn, during, after] : runs) {
        game->setActivePhase(castIn);
        Server_Card *spell = put(players[0], "Test Rally", ZoneNames::STACK);
        ASSERT_EQ(arrow(players[0], spell, wall), Response::RespOk);
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
        ASSERT_EQ(game->getEffectStatics().size(), 1);
        EXPECT_EQ(game->getEffectStatics().first().statics, (QStringList{"Lure", "Stand"}));
        for (int phase : during) {
            game->setActivePhase(phase);
            EXPECT_TRUE(combatIgnoresDefender(game, server.library, wall, 0)) << castIn << "->" << phase;
        }
        game->setActivePhase(after);
        EXPECT_TRUE(game->getEffectStatics().isEmpty()) << castIn << "->" << after;
        EXPECT_FALSE(combatIgnoresDefender(game, server.library, wall, 0));
        // The spell is in the graveyard now; put it back in the library for the next run.
        Server_CardZone *grave = players[0]->getZones().value(ZoneNames::GRAVE);
        CardToMove move;
        move.set_card_id(grave->getCards().last()->getId());
        GameEventStorage back;
        ASSERT_EQ(players[0]->moveCard(back, grave, {&move}, players[0]->getZones().value(ZoneNames::DECK), 0, 0),
                  Response::RespOk);
    }
}

// R5a: Effect-hosted `AffectedZone$ Stack` grants and the untap hold of `AddHiddenKeyword$ This card doesn't untap`.

TEST_F(EffectStaticCombatTest, EffectHostedStackAndUntapHoldSupportCheck)
{
    using rules::EffectStaticSpec;
    using rules::ScriptAbility;
    const QMap<QString, QString> svars{
        {"Cascade", "Mode$ Continuous | Affected$ Card.YouCtrl | AffectedZone$ Stack | AddKeyword$ Cascade"},
        {"Storm", "Mode$ Continuous | Affected$ Instant.YouCtrl,Sorcery.YouCtrl | AffectedZone$ Stack | "
                  "AddKeyword$ Storm"},
        {"Affinity", "Mode$ Continuous | Affected$ Card.YouCtrl | AffectedZone$ Stack | AddKeyword$ Affinity:Artifact"},
        {"Bogus", "Mode$ Continuous | Affected$ Card.YouCtrl | AffectedZone$ Stack | AddKeyword$ Cascade | Bogus$ 1"},
        {"Hold", "Mode$ Continuous | AffectedZone$ Battlefield | Affected$ Creature.RememberedPlayerCtrl | "
                 "AddHiddenKeyword$ This card doesn't untap during your next untap step."},
        {"Odd", "Mode$ Continuous | Affected$ Creature.YouCtrl | AddHiddenKeyword$ This card is purple."},
    };
    auto parse = [&](const QString &text) { return EffectStaticSpec::parse(ScriptAbility::parse(text), svars); };
    for (const char *name : {"Cascade", "Storm", "Affinity"}) {
        const EffectStaticSpec spec = parse(QStringLiteral("SP$ Effect | StaticAbilities$ ") + name);
        EXPECT_TRUE(spec.supported()) << name << ": " << spec.reasons.join(',').toStdString();
    }
    EXPECT_FALSE(parse("SP$ Effect | StaticAbilities$ Bogus").supported());
    const EffectStaticSpec hold =
        parse("SP$ Effect | ValidTgts$ Opponent | RememberObjects$ Targeted | StaticAbilities$ Hold");
    EXPECT_TRUE(hold.supported()) << hold.reasons.join(',').toStdString();
    // The static reads a remembered player the link never made.
    EXPECT_FALSE(parse("SP$ Effect | StaticAbilities$ Hold").supported());
    // A hidden keyword with no reader is not an untap hold.
    EXPECT_FALSE(parse("SP$ Effect | StaticAbilities$ Odd").supported());
    // `DontUntap$ True` is the same hold under its Forge parameter name.
    const QMap<QString, QString> alias{{"Alias", "Mode$ Continuous | Affected$ Creature.YouCtrl | DontUntap$ True"}};
    EXPECT_TRUE(
        EffectStaticSpec::parse(ScriptAbility::parse("SP$ Effect | StaticAbilities$ Alias"), alias).supported());
    // A printed static reads the same hidden keyword (Stunning Strike's shape).
    rules::CardFace printed;
    printed.statics.append(
        ScriptAbility::parse("Mode$ Continuous | Affected$ Creature.nonLegendary+EnchantedBy | "
                             "AddHiddenKeyword$ This card doesn't untap during your next untap step."));
    const rules::FaceSupport printedSupport = rules::checkSupport(printed);
    EXPECT_TRUE(printedSupport.vetoReasons.isEmpty()) << printedSupport.vetoReasons.join(',').toStdString();
}

TEST_F(EffectStaticCombatTest, EffectHostedStackCascadeCoversSpellsOnlyAndExpires)
{
    startGame();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Cascader", ZoneNames::STACK), ges), Response::RespOk);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    Server_Card *spell = put(players[0], "Test Cantrip", ZoneNames::STACK);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    EXPECT_TRUE(grantedStackKeywordsOf(game, server.library, spell).keywords.contains("Cascade"));
    EXPECT_FALSE(grantedKeywordsOf(game, server.library, bear).keywords.contains("Cascade"))
        << "a stack grant does not reach the battlefield";
    // The turn ends: the effect is gone and so is the grant.
    game->setActivePlayer(1);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
    EXPECT_FALSE(grantedStackKeywordsOf(game, server.library, spell).keywords.contains("Cascade"));
}

TEST_F(EffectStaticCombatTest, UndoTakesBackAnEffectHostedStackGrant)
{
    startGame();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Cascader", ZoneNames::STACK), ges), Response::RespOk);
    Server_Card *spell = put(players[0], "Test Cantrip", ZoneNames::STACK);
    EXPECT_TRUE(grantedStackKeywordsOf(game, server.library, spell).keywords.contains("Cascade"));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
    EXPECT_FALSE(grantedStackKeywordsOf(game, server.library, spell).keywords.contains("Cascade"));
}

TEST_F(EffectStaticCombatTest, EffectHostedStackAffinityReducesTheCastCost)
{
    startGame();
    put(players[0], "Test Gizmo", ZoneNames::TABLE);
    put(players[0], "Test Gizmo", ZoneNames::TABLE);
    Server_Card *unpriced = put(players[0], "Test Cantrip", ZoneNames::STACK);
    EXPECT_FALSE(payFree(players[0], unpriced)) << "{2} with no mana and no grant";
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Affinity", ZoneNames::STACK), ges), Response::RespOk);
    Server_Card *priced = put(players[0], "Test Cantrip", ZoneNames::STACK);
    EXPECT_TRUE(payFree(players[0], priced)) << "affinity for two artifacts pays the {2}";
}

TEST_F(EffectStaticCombatTest, EffectHostedStackStormIsCarriedAndOffersTheCastTrigger)
{
    startGame();
    GameEventStorage ges;
    put(players[0], "Test Stormer", ZoneNames::HAND);
    put(players[0], "Test Cantrip", ZoneNames::HAND);
    Server_Card *stormer = castSpell(players[0], "Test Stormer");
    ASSERT_NE(stormer, nullptr);
    ASSERT_EQ(resolve(players[0], stormer, ges), Response::RespOk);
    Server_Card *spell = castSpell(players[0], "Test Cantrip");
    ASSERT_NE(spell, nullptr);
    EXPECT_TRUE(grantedStackKeywordsOf(game, server.library, spell).keywords.contains("Storm"));
    // The cast Test Stormer is the one spell cast before this one, so its granted Storm is offered once and makes
    // one copy of the cantrip.
    const QList<Server_Card *> stack = players[0]->getZones().value(ZoneNames::STACK)->getCards();
    Server_Card *offer = nullptr;
    for (Server_Card *card : stack) {
        if (card->isOfferedTrigger() && card->getName() == QLatin1String("Test Stormer")) {
            offer = card;
        }
    }
    ASSERT_NE(offer, nullptr) << "the granted Storm trigger is offered";
    ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk);
    int copies = 0;
    for (Server_Card *card : players[0]->getZones().value(ZoneNames::STACK)->getCards()) {
        if (card != spell && !card->isOfferedTrigger() && card->getName() == QLatin1String("Test Cantrip")) {
            ++copies;
        }
    }
    EXPECT_EQ(copies, 1) << "Storm copied the spell once";
}

TEST_F(EffectStaticCombatTest, EffectHostedStackCascadeOffersTheCastTrigger)
{
    startGame();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Cascader", ZoneNames::STACK), ges), Response::RespOk);
    put(players[0], "Test Cantrip", ZoneNames::HAND);
    ASSERT_NE(castSpell(players[0], "Test Cantrip"), nullptr);
    int offers = 0;
    for (const Server_Card *card : players[0]->getZones().value(ZoneNames::STACK)->getCards()) {
        offers +=
            card->isOfferedTrigger() && card->getName() == QLatin1String("Test Cascader") ? card->getOfferCount() : 0;
    }
    EXPECT_EQ(offers, 1) << "the effect's cascade is offered once for the cast spell";
}

TEST_F(EffectStaticCombatTest, EffectHostedUntapHoldKeepsTheRememberedPlayersCreatureTapped)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::TABLE);
    GameEventStorage tap;
    ASSERT_EQ(players[0]->setCardAttrHelper(tap, 0, ZoneNames::TABLE, mine->getId(), AttrTapped, "1"),
              Response::RespOk);
    ASSERT_EQ(players[1]->setCardAttrHelper(tap, 1, ZoneNames::TABLE, theirs->getId(), AttrTapped, "1"),
              Response::RespOk);
    Server_Card *tapper = put(players[0], "Test Tapper", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], tapper, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], tapper, ges), Response::RespOk);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    // The opponent's untap step: their creature is held, the effect controller's is not.
    game->setActivePlayer(1);
    EXPECT_TRUE(theirs->getDoesntUntap());
    EXPECT_FALSE(mine->getDoesntUntap());
    GameEventStorage untap;
    players[1]->setCardAttrHelper(untap, 1, ZoneNames::TABLE, -1, AttrTapped, "0");
    EXPECT_TRUE(theirs->getTapped()) << "held through the untap step";
    // The step is over: the hold is released and a later untap-all untaps it.
    game->setActivePhase(1);
    EXPECT_FALSE(theirs->getDoesntUntap());
    GameEventStorage later;
    players[1]->setCardAttrHelper(later, 1, ZoneNames::TABLE, -1, AttrTapped, "0");
    EXPECT_FALSE(theirs->getTapped());
    // Back to the effect controller's turn: UntilYourNextTurn ends it, so the next opponent untap step holds nothing.
    game->setActivePlayer(0);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
    game->setActivePlayer(1);
    EXPECT_FALSE(theirs->getDoesntUntap());
}
