/** @file t5_effect_static_combat_test.cpp
 *  @brief t5b-effect-static-combat: Effect-hosted combat statics that need a stored player. The effect remembers,
 *         targets or was made after choosing a player, and its combat static reads that player. Made-up cards.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat_restrictions.h"
#include "game/server_effect_statics.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <algorithm>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// The server library refers to the global RNG; a standalone test defines its own (the grouped suite shares one).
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"
             "SVar:NoDamage:Mode$ AssignNoCombatDamage | ValidCard$ Card.EffectSource\n"},
    {"sentinel", "Name:Test Sentinel\nManaCost:2\nTypes:Creature Gargoyle\nPT:1/4\n"
                 "S:Mode$ AttackRestrict | IsPresent$ Card.Self+tapped | MaxAttackers$ 1 | ValidDefender$ You\n"},
    {"gizmo", "Name:Test Gizmo\nManaCost:0\nTypes:Artifact\n"
              "SVar:Cadence:Mode$ CantBlockUnless | Cost$ XChosen\n"
              "SVar:Charge:Mode$ MustAttack | ValidCreature$ Creature.YouCtrl | MustAttack$ ChosenPlayer\n"
              "SVar:LimitBlock:Mode$ BlockRestrict | MaxBlockers$ 1 | ValidDefender$ Opponent\n"
              "SVar:NoDamage:Mode$ AssignNoCombatDamage | ValidCard$ Card.EffectSource\n"},
    // The effect remembers the targeted player, and its CantAttack names that player as the defender.
    {"hush", "Name:Test Hush\nManaCost:1 U\nTypes:Sorcery\n"
             "A:SP$ Effect | ValidTgts$ Player | RememberObjects$ Targeted | StaticAbilities$ NoAttack\n"
             "SVar:NoAttack:Mode$ CantAttack | ValidCard$ Creature.YouCtrl | Target$ Player.IsRemembered\n"},
    // A ChoosePlayer link picks the opponent (the lowest index), then the Effect reads it as ChosenPlayer.
    {"incite", "Name:Test Incite\nManaCost:1 R\nTypes:Sorcery\n"
               "A:SP$ ChoosePlayer | Defined$ You | Choices$ Opponent | Random$ True | SubAbility$ DBEffect\n"
               "SVar:DBEffect:DB$ Effect | StaticAbilities$ Charge\n"
               "SVar:Charge:Mode$ MustAttack | ValidCreature$ Creature.YouCtrl | MustAttack$ ChosenPlayer\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Bear", "Test Bear", "Test Bear", "Test Gizmo", "Test Gizmo",
                             "Test Hush", "Test Incite", "Test Sentinel"}) {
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
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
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

    static CombatAttack attack(const Server_Card *attacker, int defenderPlayer, int defenderCard = -1)
    {
        CombatAttack result;
        result.attackerPlayerId = attacker->getZone()->getPlayer()->getPlayerId();
        result.attackerCardId = attacker->getId();
        result.defenderPlayerId = defenderPlayer;
        result.defenderCardId = defenderCard;
        return result;
    }

    QList<CombatIssue> issues(const QList<CombatAttack> &attacks)
    {
        return combatRestrictionIssues(game, server.library, attacks, false);
    }

    /// Adds an Effect static of @p gizmo reading @p svar, with the stored values @p chosenNumber / @p chosenPlayer.
    void addEffect(Server_Card *gizmo,
                   const QString &svar,
                   int controller = 0,
                   std::optional<int> chosenNumber = std::nullopt,
                   std::optional<int> chosenPlayer = std::nullopt)
    {
        EffectStatic entry;
        entry.controllerId = controller;
        entry.sourcePlayerId = controller;
        entry.sourceCardId = gizmo->getId();
        entry.statics = {svar};
        entry.chosenNumber = chosenNumber;
        entry.chosenPlayerId = chosenPlayer;
        game->addEffectStatic(entry);
    }
};

} // namespace

TEST_F(EffectStaticCombatTest, RememberedPlayerDefenderBarsAttacksAgainstThatPlayer)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Hush", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);

    const auto againstRemembered = issues({attack(mine, 1)});
    ASSERT_EQ(againstRemembered.size(), 1);
    EXPECT_TRUE(againstRemembered[0].reason.contains("Test Bear can't attack because of Test Hush"))
        << againstRemembered[0].reason.toStdString();
    EXPECT_TRUE(issues({attack(mine, 2)}).isEmpty()) << "only the remembered player is named";
    EXPECT_TRUE(issues({attack(mine, 0)}).isEmpty());
    // One undo unit: the restriction goes with the resolution.
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(issues({attack(mine, 1)}).isEmpty());
}

TEST_F(EffectStaticCombatTest, ChosenPlayerIsStoredAndReadByMustAttack)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *other = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Incite", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    EXPECT_EQ(game->getEffectStatics().first().chosenPlayerId, 1) << "the ChoosePlayer pick is carried";

    // One creature attacks the chosen player, the other stayed home: the one at home is reported.
    const auto stayedHome = issues({attack(other, 1)});
    ASSERT_EQ(stayedHome.size(), 1);
    EXPECT_TRUE(stayedHome[0].reason.contains("must attack if able")) << stayedHome[0].reason.toStdString();
    // Attacking someone else names the chosen player; attacking the chosen player with both is fine.
    const auto elsewhere = issues({attack(other, 2)});
    ASSERT_FALSE(elsewhere.isEmpty());
    EXPECT_TRUE(std::any_of(elsewhere.cbegin(), elsewhere.cend(), [](const CombatIssue &issue) {
        return issue.reason.contains("must attack the chosen player if able");
    }));
    EXPECT_TRUE(issues({attack(bear, 1), attack(other, 1)}).isEmpty());
}

TEST_F(EffectStaticCombatTest, AnnouncedXIsTheBlockCost)
{
    startGame();
    Server_Card *gizmo = put(players[0], "Test Gizmo", ZoneNames::TABLE);
    Server_Card *attacker = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *blocker = put(players[1], "Test Bear", ZoneNames::TABLE);
    CombatAttack combat = attack(attacker, 1);
    combat.blockers.append({1, blocker->getId()});

    addEffect(gizmo, "Cadence", 0, 2);
    const auto taxed = issues({combat});
    ASSERT_EQ(taxed.size(), 1);
    EXPECT_TRUE(taxed[0].reason.contains("pay {2} to block")) << taxed[0].reason.toStdString();
}

TEST_F(EffectStaticCombatTest, AssignNoCombatDamageIsReadFromAnEffect)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    EXPECT_FALSE(combatAssignsNone(game, server.library, bear, 0));
    addEffect(bear, "NoDamage");
    EXPECT_TRUE(combatAssignsNone(game, server.library, bear, 0));
}

TEST_F(EffectStaticCombatTest, GatedAttackRestrictAppliesOnlyWhileTapped)
{
    startGame();
    Server_Card *sentinel = put(players[0], "Test Sentinel", ZoneNames::TABLE);
    Server_Card *first = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *second = put(players[1], "Test Bear", ZoneNames::TABLE);
    const QList<CombatAttack> two{attack(first, 0), attack(second, 0)};
    EXPECT_TRUE(issues(two).isEmpty()) << "the gate (CARDNAME tapped) does not hold";
    GameEventStorage tap;
    ASSERT_EQ(players[0]->setCardAttrHelper(tap, 0, ZoneNames::TABLE, sentinel->getId(), AttrTapped, "1"),
              Response::RespOk);
    const auto capped = issues(two);
    ASSERT_EQ(capped.size(), 1);
    EXPECT_TRUE(capped[0].reason.contains("no more than 1 can attack")) << capped[0].reason.toStdString();
}

TEST_F(EffectStaticCombatTest, ScopedBlockRestrictCapsEachOpponent)
{
    startGame();
    Server_Card *gizmo = put(players[0], "Test Gizmo", ZoneNames::TABLE);
    Server_Card *attacker = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *first = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *second = put(players[1], "Test Bear", ZoneNames::TABLE);
    addEffect(gizmo, "LimitBlock");
    CombatAttack combat = attack(attacker, 1);
    combat.blockers.append({1, first->getId()});
    EXPECT_TRUE(issues({combat}).isEmpty());
    combat.blockers.append({1, second->getId()});
    EXPECT_FALSE(issues({combat}).isEmpty());
}
