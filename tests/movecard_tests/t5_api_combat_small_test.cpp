/** @file t5_api_combat_small_test.cpp
 *  @brief t5b-api-combat-small: BecomesBlocked, Block and SwitchBlock, and what AssignGroup reads.
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"ogre", "Name:Test Ogre\nManaCost:4 G\nTypes:Creature Ogre\nPT:4/4\n"},
    {"wall", "Name:Test Wall\nManaCost:1 W\nTypes:Creature Wall\nPT:0/4\n"},
    // BecomesBlocked, no target: every attacking creature becomes blocked.
    {"mark", "Name:Test Mark\nManaCost:1\nTypes:Instant\n"
             "A:SP$ BecomesBlocked | Defined$ Valid Creature.attacking | SpellDescription$ Mark them.\n"},
    // BecomesBlocked with a target, remembered for the follow-up damage link (Choking Vines' shape).
    {"aimmark", "Name:Test Aim Mark\nManaCost:1\nTypes:Instant\n"
                "A:SP$ BecomesBlocked | ValidTgts$ Creature.attacking | RememberTargets$ True | SubAbility$ DBTap\n"
                "SVar:DBTap:DB$ Tap | Defined$ Remembered\n"
                "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    // Block: the lurer blocks an unblocked attacker that is attacking its controller.
    {"lurer", "Name:Test Lurer\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"
              "A:AB$ Block | Cost$ 0 | DefinedAttacker$ Valid Creature.attackingYou | "
              "DefinedBlocker$ Self\n"},
    // SwitchBlock: the two targeted blockers exchange their blocked attackers.
    {"swapper", "Name:Test Swapper\nManaCost:2\nTypes:Creature Human\nPT:1/1\n"
                "A:AB$ SwitchBlock | Cost$ 0 | TargetMin$ 2 | TargetMax$ 2 | "
                "ValidTgts$ Creature.blocking+YouCtrl | TargetsWithSameController$ True | "
                "DefinedAttacker$ Valid Creature.blockedByValidThisTurn Targeted | DefinedBlocker$ Targeted | "
                "RemoveFromCombat$ True\n"},
    // AssignGroup is the friend-or-foe grouping.
    {"assigner", "Name:Test Assigner\nManaCost:1\nTypes:Sorcery\n"
                 "A:SP$ AssignGroup | Defined$ Player | Choices$ FriendRepeat,FoeRepeat | AILogic$ FriendOrFoe\n"
                 "SVar:FriendRepeat:DB$ GainLife | Defined$ Remembered | LifeAmount$ 1\n"
                 "SVar:FoeRepeat:DB$ LoseLife | Defined$ Remembered | LifeAmount$ 1\n"},
    // Watches itself become blocked (Gustcloak Sentinel's shape).
    {"sentinel", "Name:Test Sentinel\nManaCost:1 W\nTypes:Creature Human Soldier\nPT:2/2\n"
                 "T:Mode$ AttackerBlocked | ValidCard$ Card.Self | Execute$ TrigLife\n"
                 "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    // Forces a block of any attacking creature, and watches itself block.
    {"forcer", "Name:Test Forcer\nManaCost:1 W\nTypes:Creature Human Soldier\nPT:2/2\n"
               "A:AB$ Block | Cost$ 0 | DefinedAttacker$ Valid Creature.attacking | DefinedBlocker$ Self\n"
               "T:Mode$ Blocks | ValidCard$ Card.Self | Execute$ TrigLife\n"
               "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    // Can block one additional creature.
    {"ox", "Name:Test Ox\nManaCost:2 W\nTypes:Creature Ox\nPT:1/4\n"
           "S:Mode$ Continuous | AffectedDefined$ Self | CanBlockAmount$ 1\n"},
    {"walker", "Name:Test Walker\nManaCost:3\nTypes:Planeswalker Test\nLoyalty:3\n"},
    // #2069: real cards, as written in the Forge card scripts.
    {"gustcloak", R"SCRIPT(Name:Test Creature Alpha
ManaCost:2 W W
Types:Creature Human Soldier
PT:3/3
T:Mode$ AttackerBlocked | ValidCard$ Card.Self | Execute$ TrigUntapRemove | TriggerZones$ Battlefield | OptionalDecider$ You | TriggerDescription$ Whenever CARDNAME becomes blocked, you may untap it and remove it from combat.
SVar:TrigUntapRemove:DB$ Untap | SubAbility$ DBRemoveCombat
SVar:DBRemoveCombat:DB$ RemoveFromCombat
Oracle:
)SCRIPT"},
    {"dazzling", R"SCRIPT(Name:Test Instant Bravo
ManaCost:2 W
Types:Instant
A:SP$ BecomesBlocked | ValidTgts$ Creature.attacking+unblocked | TgtPrompt$ Select target unblocked attacking creature | SubAbility$ DelTrigSlowtrip | ActivationPhases$ Declare Blockers | SpellDescription$ Target unblocked attacking creature becomes blocked. (This spell works on creatures that can't be blocked.) Draw a card at the beginning of the next turn's upkeep.
SVar:DelTrigSlowtrip:DB$ DelayedTrigger | NextTurn$ True | Mode$ Phase | Phase$ Upkeep | ValidPlayer$ Player | Execute$ DrawSlowtrip | TriggerDescription$ Draw a card.
SVar:DrawSlowtrip:DB$ Draw | Defined$ You
Oracle:
)SCRIPT"},
    {"nobleox", R"SCRIPT(Name:Test Creature Charlie
ManaCost:3 W
Types:Creature Noble Ox
PT:2/4
K:Flash
S:Mode$ Continuous | AffectedDefined$ Self | CanBlockAny$ True | Description$ CARDNAME can block any number of creatures.
T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigBlock | TriggerDescription$ When CARDNAME enters the battlefield, all unblocked creatures attacking you become blocked by CARDNAME.
SVar:TrigBlock:DB$ Block | DefinedAttacker$ Valid Creature.attackingYou+unblocked | DefinedBlocker$ Self
Oracle:
)SCRIPT"},
    {"prideguardian", R"SCRIPT(Name:Test Creature Delta
ManaCost:W
Types:Creature Cat Monk
PT:0/3
K:Defender
T:Mode$ Blocks | ValidCard$ Card.Self | Execute$ TrigGainLife | TriggerDescription$ Whenever CARDNAME blocks, you gain 3 life.
SVar:TrigGainLife:DB$ GainLife | Defined$ You | LifeAmount$ 3
Oracle:
)SCRIPT"},
    {"bandedwatcher1", R"SCRIPT(Name:Test Banded Watcher One
ManaCost:1 W
Types:Creature Soldier
PT:2/2
K:Banding
T:Mode$ AttackerBlocked | ValidCard$ Card.Self | Execute$ TrigGainLife
SVar:TrigGainLife:DB$ GainLife | LifeAmount$ 1
)SCRIPT"},
    {"bandedwatcher2", R"SCRIPT(Name:Test Banded Watcher Two
ManaCost:1 W
Types:Creature Soldier
PT:2/2
K:Banding
T:Mode$ AttackerBlocked | ValidCard$ Card.Self | Execute$ TrigGainLife
SVar:TrigGainLife:DB$ GainLife | LifeAmount$ 1
)SCRIPT"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Ogre", "Test Wall", "Test Mark", "Test Aim Mark", "Test Lurer",
                             "Test Swapper", "Test Assigner", "Test Sentinel", "Test Forcer", "Test Ox", "Test Walker",
                             "Test Creature Alpha", "Test Instant Bravo", "Test Creature Charlie",
                             "Test Creature Delta", "Test Banded Watcher One", "Test Banded Watcher Two"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

/// The support side: the reason list a chain check gives for one link.
static bool supported(const char *line)
{
    return rules::checkAbilityLink(rules::ScriptAbility::parse(line)).isEmpty();
}

class T5ApiCombatSmallTest : public ::testing::Test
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
                move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? index : cards[index]->getId());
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

    static constexpr int kDeclareAttackers = 5;
    static constexpr int kDeclareBlockers = 6;

    /// Declares @p card as an attacker of @p defender (or of their @p defenderCard).
    void declareOk(Server_Card *card, int defender = 1, int defenderCard = -1)
    {
        Command_DeclareAttacker cmd;
        cmd.set_card_id(card->getId());
        cmd.set_defender_player_id(defender);
        cmd.set_defender_card_id(defenderCard);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdDeclareAttacker(cmd, rc, ges), Response::RespOk);
    }

    /// Puts the attackers out, confirms them and moves to the declare blockers step.
    void attackAndAdvance(const QList<Server_Card *> &attackers, int defender = 1, int defenderCard = -1)
    {
        game->setActivePhase(kDeclareAttackers);
        for (Server_Card *card : attackers) {
            declareOk(card, defender, defenderCard);
        }
        Command_ConfirmCombat confirm;
        confirm.set_step(Command_ConfirmCombat::ATTACKERS);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
        game->setActivePhase(kDeclareBlockers);
        ASSERT_TRUE(game->getCombat().isActive());
    }

    static Response::ResponseCode
    block(Server_Player *player, Server_Card *card, int attackerPlayer, int attackerCard, GameEventStorage &ges)
    {
        Command_DeclareBlocker cmd;
        cmd.set_card_id(card->getId());
        cmd.set_attacker_player_id(attackerPlayer);
        cmd.set_attacker_card_id(attackerCard);
        ResponseContainer local(0);
        return player->cmdDeclareBlocker(cmd, local, ges);
    }

    static Response::ResponseCode arrow(Server_Player *player, Server_Card *spell, Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(player->getPlayerId());
        cmd.set_start_zone(spell->getZone()->getName().toStdString());
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer local(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, local, ges);
    }

    /// Activates ability @p index of @p source, aims it at @p targets in order, and resolves it.
    Response::ResponseCode
    activate(Server_Player *player, Server_Card *source, const QList<Server_Card *> &targets, GameEventStorage &ges)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(source->getId());
        cmd.set_ability_index(0);
        const Response::ResponseCode code = player->cmdActivateAbility(cmd, rc, ges);
        if (code != Response::RespOk) {
            return code;
        }
        Server_Card *ability = zone(player, ZoneNames::STACK)->getCards().last();
        for (Server_Card *target : targets) {
            if (arrow(player, ability, target) != Response::RespOk) {
                return Response::RespInternalError;
            }
        }
        Command_ResolveCard resolve;
        resolve.set_card_id(ability->getId());
        return player->cmdResolveCard(resolve, rc, ges);
    }

    Response::ResponseCode resolveCard(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        return player->cmdResolveCard(cmd, rc, ges);
    }

    Response::ResponseCode undo(Server_Player *player = nullptr)
    {
        Command_UndoResolve cmd;
        GameEventStorage ges;
        return (player ? player : players[0])->cmdUndoResolve(cmd, rc, ges);
    }

    const CombatAttack *attackOf(const Server_Card *card, int player = 0) const
    {
        return game->getCombat().findAttack(player, card->getId());
    }

    /// The trigger tokens @p player's triggers offered and that are still on the stack.
    static int offers(Server_Player *player)
    {
        int count = 0;
        for (const Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            count += card->isOfferedTrigger() ? 1 : 0;
        }
        return count;
    }

    /// How many triggers @p player's offers on the stack stand for (identical ones from one event share a token).
    static int members(Server_Player *player)
    {
        int count = 0;
        for (const Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            count += card->isOfferedTrigger() ? card->getOfferCount() : 0;
        }
        return count;
    }

    /// The defender (@p player) confirms their blockers.
    Response::ResponseCode confirmBlockers(Server_Player *player, bool unconfirm = false)
    {
        Command_ConfirmCombat confirm;
        confirm.set_step(Command_ConfirmCombat::BLOCKERS);
        confirm.set_unconfirm(unconfirm);
        GameEventStorage ges;
        return player->cmdConfirmCombat(confirm, rc, ges);
    }

    /// Puts @p spell (already on @p player's stack) at @p targets and resolves it.
    Response::ResponseCode
    castAt(Server_Player *player, Server_Card *spell, const QList<Server_Card *> &targets, GameEventStorage &ges)
    {
        for (Server_Card *target : targets) {
            if (arrow(player, spell, target) != Response::RespOk) {
                return Response::RespInternalError;
            }
        }
        return resolveCard(player, spell, ges);
    }

    static QString refusalOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }
};

TEST_F(T5ApiCombatSmallTest, SupportCheck)
{
    EXPECT_TRUE(supported("SP$ BecomesBlocked | Defined$ Valid Creature.attacking"));
    EXPECT_TRUE(
        supported("SP$ BecomesBlocked | ValidTgts$ Creature.attacking+unblocked | TargetMin$ 0 | TargetMax$ 1"));
    EXPECT_TRUE(supported("DB$ Block | DefinedAttacker$ ChosenCard | DefinedBlocker$ ParentTarget"));
    EXPECT_TRUE(supported("DB$ Block | DefinedAttacker$ Valid Creature.attackingYou | DefinedBlocker$ Self"));
    EXPECT_TRUE(supported("AB$ SwitchBlock | Cost$ T | TargetMin$ 2 | TargetMax$ 2 | "
                          "ValidTgts$ Creature.blocking+OppCtrl | TargetsWithSameController$ True | "
                          "DefinedAttacker$ Valid Creature.blockedByValidThisTurn Targeted | DefinedBlocker$ "
                          "Targeted | RemoveFromCombat$ True"));
    // Shapes the handler doesn't read stay manual.
    EXPECT_FALSE(supported("SP$ BecomesBlocked | ValidTgts$ Player"));
    EXPECT_FALSE(supported("DB$ Block | DefinedAttacker$ ChosenCard"));
    EXPECT_FALSE(supported("AB$ SwitchBlock | TargetMin$ 2 | TargetMax$ 2 | ValidTgts$ Creature.blocking | "
                           "DefinedAttacker$ Targeted | DefinedBlocker$ Targeted"));
    // AssignGroup (friend or foe) is read when it groups every player (#2589); other subjects and options stay manual.
    EXPECT_TRUE(supported("SP$ AssignGroup | Defined$ Player | Choices$ FriendRepeat,FoeRepeat"));
    EXPECT_FALSE(supported("SP$ AssignGroup | Defined$ Opponent | Choices$ FriendRepeat,FoeRepeat"));
    EXPECT_FALSE(supported("SP$ AssignGroup | Defined$ Player | Choices$ FriendRepeat,FoeRepeat | Bogus$ True"));
}

TEST_F(T5ApiCombatSmallTest, BecomesBlockedMarksTheAttackersAndUndoRestores)
{
    startGame();
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *ogre = place(players[0], "Test Ogre", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(ogre, nullptr);
    attackAndAdvance({bear, ogre});
    ASSERT_EQ(game->getCombat().getAttacks().size(), 2);

    Server_Card *spell = place(players[0], "Test Mark", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolveCard(players[0], spell, ges), Response::RespOk);

    for (const CombatAttack &attack : game->getCombat().getAttacks()) {
        EXPECT_TRUE(attack.blocked) << "a blocked attacker with no blocker is still blocked";
        EXPECT_TRUE(attack.blockers.isEmpty());
    }

    ASSERT_EQ(undo(), Response::RespOk);
    for (const CombatAttack &attack : game->getCombat().getAttacks()) {
        EXPECT_FALSE(attack.blocked);
    }
}

TEST_F(T5ApiCombatSmallTest, BecomesBlockedRemembersItsTargetForTheNextLink)
{
    startGame();
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    attackAndAdvance({bear});

    bear->setTapped(false); // attacking tapped it; the tap link has something to do
    Server_Card *spell = place(players[0], "Test Aim Mark", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolveCard(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();

    ASSERT_NE(attackOf(bear), nullptr);
    EXPECT_TRUE(attackOf(bear)->blocked);
    EXPECT_TRUE(bear->getTapped()) << "the remembered target is tapped by the later link";

    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_FALSE(attackOf(bear)->blocked);
    EXPECT_FALSE(bear->getTapped());
}

TEST_F(T5ApiCombatSmallTest, BlockPairsTheBlockerWithTheAttackerAndUndoRemovesIt)
{
    startGame();
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    attackAndAdvance({bear});
    Server_Card *lurer = place(players[1], "Test Lurer", ZoneNames::TABLE);
    ASSERT_NE(lurer, nullptr);

    GameEventStorage ges;
    ASSERT_EQ(activate(players[1], lurer, {}, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(refusalOf(ges).isEmpty()) << refusalOf(ges).toStdString();
    EXPECT_EQ(zone(players[1], ZoneNames::STACK)->getCards().size(), 0) << "the ability resolved";
    ASSERT_NE(attackOf(bear), nullptr);
    EXPECT_TRUE(attackOf(bear)->blocked);
    const QList<QPair<int, int>> expected = {{players[1]->getPlayerId(), lurer->getId()}};
    EXPECT_EQ(attackOf(bear)->blockers, expected);

    ASSERT_EQ(undo(players[1]), Response::RespOk);
    EXPECT_FALSE(attackOf(bear)->blocked);
    EXPECT_TRUE(attackOf(bear)->blockers.isEmpty());
}

TEST_F(T5ApiCombatSmallTest, SwitchBlockExchangesTheBlockersAndUndoPutsThemBack)
{
    startGame();
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *ogre = place(players[0], "Test Ogre", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(ogre, nullptr);
    attackAndAdvance({bear, ogre});
    Server_Card *wallA = place(players[1], "Test Wall", ZoneNames::TABLE);
    Server_Card *wallB = place(players[1], "Test Wall", ZoneNames::TABLE);
    Server_Card *swapper = place(players[1], "Test Swapper", ZoneNames::TABLE);
    ASSERT_NE(wallA, nullptr);
    ASSERT_NE(wallB, nullptr);
    ASSERT_NE(swapper, nullptr);
    {
        GameEventStorage ges;
        ASSERT_EQ(block(players[1], wallA, players[0]->getPlayerId(), bear->getId(), ges), Response::RespOk);
        ASSERT_EQ(block(players[1], wallB, players[0]->getPlayerId(), ogre->getId(), ges), Response::RespOk);
        Command_ConfirmCombat confirm;
        confirm.set_step(Command_ConfirmCombat::BLOCKERS);
        ASSERT_EQ(players[1]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
    }
    ASSERT_EQ(attackOf(bear)->blockers.size(), 1);
    ASSERT_EQ(attackOf(ogre)->blockers.size(), 1);
    const int wallAId = wallA->getId();
    const int wallBId = wallB->getId();
    const int defender = players[1]->getPlayerId();
    EXPECT_TRUE(attackOf(bear)->blockers.contains({defender, wallAId}));
    EXPECT_TRUE(attackOf(ogre)->blockers.contains({defender, wallBId}));

    GameEventStorage ges;
    ASSERT_EQ(activate(players[1], swapper, {wallA, wallB}, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(attackOf(bear)->blockers.contains({defender, wallBId}));
    EXPECT_FALSE(attackOf(bear)->blockers.contains({defender, wallAId}));
    EXPECT_TRUE(attackOf(ogre)->blockers.contains({defender, wallAId}));
    EXPECT_FALSE(attackOf(ogre)->blockers.contains({defender, wallBId}));

    ASSERT_EQ(undo(players[1]), Response::RespOk);
    EXPECT_TRUE(attackOf(bear)->blockers.contains({defender, wallAId}));
    EXPECT_TRUE(attackOf(ogre)->blockers.contains({defender, wallBId}));
}

TEST_F(T5ApiCombatSmallTest, BecomesBlockedOffersTheBecomesBlockedTriggerEvenWithNoBlocker)
{
    startGame();
    Server_Card *sentinel = place(players[0], "Test Sentinel", ZoneNames::TABLE);
    ASSERT_NE(sentinel, nullptr);
    attackAndAdvance({sentinel});
    Server_Card *spell = place(players[0], "Test Mark", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolveCard(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(attackOf(sentinel), nullptr);
    EXPECT_TRUE(attackOf(sentinel)->blocked);
    EXPECT_TRUE(attackOf(sentinel)->blockers.isEmpty());
    EXPECT_EQ(offers(players[0]), 1) << "a creature made blocked with no blocker still becomes blocked";

    ASSERT_EQ(undo(), Response::RespOk);
    EXPECT_FALSE(attackOf(sentinel)->blocked);
}

TEST_F(T5ApiCombatSmallTest, BlockOffersBecomesBlockedAndBlocksTriggers)
{
    startGame();
    Server_Card *sentinel = place(players[0], "Test Sentinel", ZoneNames::TABLE);
    ASSERT_NE(sentinel, nullptr);
    attackAndAdvance({sentinel});
    Server_Card *forcer = place(players[1], "Test Forcer", ZoneNames::TABLE);
    ASSERT_NE(forcer, nullptr);

    GameEventStorage ges;
    ASSERT_EQ(activate(players[1], forcer, {}, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_NE(attackOf(sentinel), nullptr);
    EXPECT_TRUE(attackOf(sentinel)->blocked);
    EXPECT_EQ(offers(players[0]), 1) << "the attacker's becomes-blocked trigger";
    EXPECT_EQ(offers(players[1]), 1) << "the blocker's blocks trigger";

    ASSERT_EQ(undo(players[1]), Response::RespOk);
    EXPECT_FALSE(attackOf(sentinel)->blocked);
    EXPECT_TRUE(attackOf(sentinel)->blockers.isEmpty());
}

TEST_F(T5ApiCombatSmallTest, BlockEffectReportsEveryBandMemberAsBlocked)
{
    startGame();
    Server_Card *one = place(players[0], "Test Banded Watcher One", ZoneNames::TABLE);
    Server_Card *two = place(players[0], "Test Banded Watcher Two", ZoneNames::TABLE);
    ASSERT_NE(one, nullptr);
    ASSERT_NE(two, nullptr);
    attackAndAdvance({one, two});
    ASSERT_NE(attackOf(one)->bandId, 0);
    ASSERT_EQ(attackOf(one)->bandId, attackOf(two)->bandId);
    Server_Card *forcer = place(players[1], "Test Forcer", ZoneNames::TABLE);
    ASSERT_NE(forcer, nullptr);

    GameEventStorage ges;
    ASSERT_EQ(activate(players[1], forcer, {}, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(attackOf(one)->blocked);
    EXPECT_TRUE(attackOf(two)->blocked);
    EXPECT_EQ(offers(players[0]), 2) << "both band members become blocked";
}

TEST_F(T5ApiCombatSmallTest, BlockDoesNotBlockAnAttackerAttackingSomeoneElse)
{
    startGame();
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    attackAndAdvance({bear}, 2); // attacking player 2, not the blocker's controller
    Server_Card *forcer = place(players[1], "Test Forcer", ZoneNames::TABLE);
    ASSERT_NE(forcer, nullptr);

    GameEventStorage ges;
    ASSERT_EQ(activate(players[1], forcer, {}, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_NE(attackOf(bear), nullptr);
    EXPECT_FALSE(attackOf(bear)->blocked);
    EXPECT_TRUE(attackOf(bear)->blockers.isEmpty());
    EXPECT_EQ(offers(players[1]), 0);
}

TEST_F(T5ApiCombatSmallTest, BlockBlocksAnAttackerOfTheBlockersPlaneswalker)
{
    startGame();
    Server_Card *walker = place(players[1], "Test Walker", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(walker, nullptr);
    ASSERT_NE(bear, nullptr);
    attackAndAdvance({bear}, 1, walker->getId());
    Server_Card *forcer = place(players[1], "Test Forcer", ZoneNames::TABLE);
    ASSERT_NE(forcer, nullptr);

    GameEventStorage ges;
    ASSERT_EQ(activate(players[1], forcer, {}, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_NE(attackOf(bear), nullptr);
    EXPECT_TRUE(attackOf(bear)->blocked);
    EXPECT_EQ(attackOf(bear)->blockers.size(), 1);
}

TEST_F(T5ApiCombatSmallTest, SwitchBlockLetsACreatureThatCanBlockTwoEndUpBlockingTwo)
{
    startGame();
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *ogre = place(players[0], "Test Ogre", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(ogre, nullptr);
    attackAndAdvance({bear, ogre});
    Server_Card *oxA = place(players[1], "Test Ox", ZoneNames::TABLE);
    Server_Card *oxB = place(players[1], "Test Ox", ZoneNames::TABLE);
    Server_Card *swapper = place(players[1], "Test Swapper", ZoneNames::TABLE);
    ASSERT_NE(oxA, nullptr);
    ASSERT_NE(oxB, nullptr);
    ASSERT_NE(swapper, nullptr);
    {
        GameEventStorage ges;
        ASSERT_EQ(block(players[1], oxA, players[0]->getPlayerId(), bear->getId(), ges), Response::RespOk);
        ASSERT_EQ(block(players[1], oxA, players[0]->getPlayerId(), ogre->getId(), ges), Response::RespOk);
        ASSERT_EQ(block(players[1], oxB, players[0]->getPlayerId(), bear->getId(), ges), Response::RespOk);
        Command_ConfirmCombat confirm;
        confirm.set_step(Command_ConfirmCombat::BLOCKERS);
        ASSERT_EQ(players[1]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
    }
    const int defender = players[1]->getPlayerId();
    const int oxAId = oxA->getId();
    const int oxBId = oxB->getId();
    ASSERT_EQ(attackOf(bear)->blockers.size(), 2);
    ASSERT_EQ(attackOf(ogre)->blockers.size(), 1);

    // oxB takes over both attackers of oxA and can block both.
    GameEventStorage ges;
    ASSERT_EQ(activate(players[1], swapper, {oxB, oxA}, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(attackOf(bear)->blockers.contains({defender, oxBId}));
    EXPECT_TRUE(attackOf(ogre)->blockers.contains({defender, oxBId}));
    EXPECT_TRUE(attackOf(bear)->blockers.contains({defender, oxAId}));
}

TEST_F(T5ApiCombatSmallTest, SwitchBlockRefusesMoreBlocksThanTheBlockerCanTake)
{
    startGame();
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *ogre = place(players[0], "Test Ogre", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(ogre, nullptr);
    attackAndAdvance({bear, ogre});
    Server_Card *ox = place(players[1], "Test Ox", ZoneNames::TABLE);
    Server_Card *wall = place(players[1], "Test Wall", ZoneNames::TABLE);
    Server_Card *swapper = place(players[1], "Test Swapper", ZoneNames::TABLE);
    ASSERT_NE(ox, nullptr);
    ASSERT_NE(wall, nullptr);
    ASSERT_NE(swapper, nullptr);
    {
        GameEventStorage ges;
        ASSERT_EQ(block(players[1], ox, players[0]->getPlayerId(), bear->getId(), ges), Response::RespOk);
        ASSERT_EQ(block(players[1], ox, players[0]->getPlayerId(), ogre->getId(), ges), Response::RespOk);
        ASSERT_EQ(block(players[1], wall, players[0]->getPlayerId(), bear->getId(), ges), Response::RespOk);
        Command_ConfirmCombat confirm;
        confirm.set_step(Command_ConfirmCombat::BLOCKERS);
        ASSERT_EQ(players[1]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
    }
    const int defender = players[1]->getPlayerId();
    const int oxId = ox->getId();
    const int wallId = wall->getId();
    ASSERT_EQ(attackOf(bear)->blockers.size(), 2);
    ASSERT_EQ(attackOf(ogre)->blockers.size(), 1);

    // The wall would take over both of the ox's attackers, but it can block only one: nothing happens.
    GameEventStorage ges;
    ASSERT_EQ(activate(players[1], swapper, {wall, ox}, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(attackOf(bear)->blockers.contains({defender, wallId}));
    EXPECT_TRUE(attackOf(bear)->blockers.contains({defender, oxId}));
    EXPECT_TRUE(attackOf(ogre)->blockers.contains({defender, oxId}));
}

// ---- #2069: block events raised by effects -------------------------------------------------------------------------
// Gustcloak Sentinel, Pride Guardian, Dazzling Beauty and Noble Ox are the Forge-syntax scripts. "Unblocked" only
// exists once the blockers are declared (confirmed here), so Dazzling Beauty and Noble Ox act after the confirmation;
// the Test Mark's BecomesBlocked and the Test Forcer's Block act before it, while the defender is still declaring.

TEST_F(T5ApiCombatSmallTest, DazzlingBeautyAfterTheBlockersFiresGustcloakSentinelOnce)
{
    startGame();
    Server_Card *sentinel = place(players[0], "Test Creature Alpha", ZoneNames::TABLE);
    ASSERT_NE(sentinel, nullptr);
    attackAndAdvance({sentinel});
    ASSERT_EQ(confirmBlockers(players[1]), Response::RespOk);
    ASSERT_EQ(members(players[0]), 0) << "unblocked: no becomes-blocked trigger yet";

    Server_Card *spell = place(players[1], "Test Instant Bravo", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(castAt(players[1], spell, {sentinel}, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_NE(attackOf(sentinel), nullptr);
    EXPECT_TRUE(attackOf(sentinel)->blocked);
    EXPECT_EQ(members(players[0]), 1) << "Test Creature Alpha's becomes-blocked trigger";
}

TEST_F(T5ApiCombatSmallTest, DazzlingBeautyFiresTheUnblockedSentinelButNotTheBlockedOneAgain)
{
    startGame();
    Server_Card *sentinel = place(players[0], "Test Creature Alpha", ZoneNames::TABLE);
    Server_Card *other = place(players[0], "Test Creature Alpha", ZoneNames::TABLE);
    ASSERT_NE(sentinel, nullptr);
    ASSERT_NE(other, nullptr);
    attackAndAdvance({sentinel, other});
    Server_Card *guardian = place(players[1], "Test Creature Delta", ZoneNames::TABLE);
    ASSERT_NE(guardian, nullptr);
    {
        GameEventStorage ges;
        ASSERT_EQ(block(players[1], guardian, players[0]->getPlayerId(), other->getId(), ges), Response::RespOk);
    }
    ASSERT_EQ(confirmBlockers(players[1]), Response::RespOk);
    ASSERT_EQ(members(players[0]), 1) << "the blocked Sentinel's trigger, from the declaration";
    ASSERT_EQ(members(players[1]), 1) << "Test Creature Delta's blocks trigger, from the declaration";

    Server_Card *spell = place(players[1], "Test Instant Bravo", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(castAt(players[1], spell, {sentinel}, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(attackOf(sentinel)->blocked);
    EXPECT_EQ(members(players[0]), 2) << "the unblocked Sentinel now becomes blocked too";
    EXPECT_EQ(members(players[1]), 1) << "Test Instant Bravo adds no blocker, so nothing blocks";
}

TEST_F(T5ApiCombatSmallTest, BecomesBlockedBeforeTheConfirmationFiresGustcloakSentinelOnlyOnce)
{
    startGame();
    Server_Card *sentinel = place(players[0], "Test Creature Alpha", ZoneNames::TABLE);
    ASSERT_NE(sentinel, nullptr);
    attackAndAdvance({sentinel});

    Server_Card *spell = place(players[1], "Test Mark", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    {
        GameEventStorage ges;
        ASSERT_EQ(resolveCard(players[1], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    }
    EXPECT_TRUE(attackOf(sentinel)->blocked);
    EXPECT_EQ(members(players[0]), 1) << "the trigger fires when the effect makes it blocked";

    ASSERT_EQ(confirmBlockers(players[1]), Response::RespOk);
    EXPECT_EQ(members(players[0]), 1) << "confirming the blockers must not offer it a second time";

    // Unconfirming and confirming again neither takes it back nor offers it again.
    ASSERT_EQ(confirmBlockers(players[1], true), Response::RespOk);
    EXPECT_EQ(members(players[0]), 1);
    ASSERT_EQ(confirmBlockers(players[1]), Response::RespOk);
    EXPECT_EQ(members(players[0]), 1);
}

TEST_F(T5ApiCombatSmallTest, NobleOxAfterTheBlockersFiresEachTriggerOnceAcrossAReconfirmation)
{
    startGame();
    Server_Card *sentinel = place(players[0], "Test Creature Alpha", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(sentinel, nullptr);
    ASSERT_NE(bear, nullptr);
    attackAndAdvance({sentinel, bear});
    Server_Card *guardian = place(players[1], "Test Creature Delta", ZoneNames::TABLE);
    ASSERT_NE(guardian, nullptr);
    {
        GameEventStorage ges;
        ASSERT_EQ(block(players[1], guardian, players[0]->getPlayerId(), bear->getId(), ges), Response::RespOk);
    }
    ASSERT_EQ(confirmBlockers(players[1]), Response::RespOk);
    ASSERT_EQ(members(players[1]), 1) << "Test Creature Delta's blocks trigger";

    // Noble Ox (flash) resolves; its enters trigger blocks every unblocked attacker: the Sentinel, not the bear.
    Server_Card *oxSpell = place(players[1], "Test Creature Charlie", ZoneNames::STACK);
    ASSERT_NE(oxSpell, nullptr);
    {
        // As a client's command: the enters trigger is offered when the command finishes.
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(oxSpell->getId());
        ResponseContainer local(0);
        GameEventStorage ges;
        ASSERT_EQ(players[1]->processGameCommand(command, local, ges), Response::RespOk)
            << refusalOf(ges).toStdString();
    }
    ASSERT_EQ(members(players[1]), 2) << "Test Creature Charlie's enters trigger joins Test Creature Delta's";
    Server_Card *oxTrigger = zone(players[1], ZoneNames::STACK)->getCards().last();
    ASSERT_TRUE(oxTrigger->isOfferedTrigger());
    {
        GameEventStorage ges;
        ASSERT_EQ(resolveCard(players[1], oxTrigger, ges), Response::RespOk) << refusalOf(ges).toStdString();
    }
    Server_Card *ox = nullptr;
    for (Server_Card *card : zone(players[1], ZoneNames::TABLE)->getCards()) {
        ox = card->getName() == QLatin1String("Test Creature Charlie") ? card : ox;
    }
    ASSERT_NE(ox, nullptr);
    EXPECT_TRUE(attackOf(sentinel)->blockers.contains({players[1]->getPlayerId(), ox->getId()}));
    EXPECT_FALSE(attackOf(bear)->blockers.contains({players[1]->getPlayerId(), ox->getId()}));
    EXPECT_EQ(members(players[0]), 1) << "the Sentinel's becomes-blocked trigger, from Test Creature Charlie";

    // Unconfirming takes the offers back; confirming again offers each of them once.
    ASSERT_EQ(confirmBlockers(players[1], true), Response::RespOk);
    ASSERT_EQ(confirmBlockers(players[1]), Response::RespOk);
    EXPECT_EQ(members(players[0]), 1);
    EXPECT_EQ(members(players[1]), 1);
}

TEST_F(T5ApiCombatSmallTest, AnEarlyEffectBlockTakenBackLetsTheNextBlockFireAgain)
{
    startGame();
    Server_Card *sentinel = place(players[0], "Test Creature Alpha", ZoneNames::TABLE);
    ASSERT_NE(sentinel, nullptr);
    attackAndAdvance({sentinel});
    Server_Card *forcer = place(players[1], "Test Forcer", ZoneNames::TABLE);
    Server_Card *guardian = place(players[1], "Test Creature Delta", ZoneNames::TABLE);
    ASSERT_NE(forcer, nullptr);
    ASSERT_NE(guardian, nullptr);
    {
        GameEventStorage ges;
        ASSERT_EQ(activate(players[1], forcer, {}, ges), Response::RespOk) << refusalOf(ges).toStdString();
    }
    ASSERT_EQ(members(players[0]), 1) << "the Sentinel's becomes-blocked trigger, from the forced block";

    // The defender takes the forced block back, leaving the Sentinel unblocked, and declares Pride Guardian on it.
    {
        Command_DeclareBlocker cmd;
        cmd.set_card_id(forcer->getId());
        cmd.set_attacker_player_id(players[0]->getPlayerId());
        cmd.set_attacker_card_id(sentinel->getId());
        cmd.set_remove(true);
        ResponseContainer local(0);
        GameEventStorage ges;
        ASSERT_EQ(players[1]->cmdDeclareBlocker(cmd, local, ges), Response::RespOk);
    }
    ASSERT_FALSE(attackOf(sentinel)->blocked);
    {
        GameEventStorage ges;
        ASSERT_EQ(block(players[1], guardian, players[0]->getPlayerId(), sentinel->getId(), ges), Response::RespOk);
    }
    const int before = members(players[1]);
    ASSERT_EQ(confirmBlockers(players[1]), Response::RespOk);
    EXPECT_EQ(members(players[0]), 2) << "unblocked again, the Sentinel becomes blocked again by Test Creature Delta";
    EXPECT_EQ(members(players[1]), before + 1) << "Test Creature Delta's blocks trigger";
}

TEST_F(T5ApiCombatSmallTest, AnEarlyForcedBlockFiresItsBlocksTriggerOnlyOnce)
{
    startGame();
    Server_Card *sentinel = place(players[0], "Test Creature Alpha", ZoneNames::TABLE);
    ASSERT_NE(sentinel, nullptr);
    attackAndAdvance({sentinel});
    Server_Card *forcer = place(players[1], "Test Forcer", ZoneNames::TABLE);
    ASSERT_NE(forcer, nullptr);
    {
        GameEventStorage ges;
        ASSERT_EQ(activate(players[1], forcer, {}, ges), Response::RespOk) << refusalOf(ges).toStdString();
    }
    ASSERT_EQ(members(players[0]), 1) << "the Sentinel's becomes-blocked trigger";
    ASSERT_EQ(members(players[1]), 1) << "the forcer's blocks trigger";

    ASSERT_EQ(confirmBlockers(players[1]), Response::RespOk);
    EXPECT_EQ(members(players[0]), 1) << "the confirmation must not offer the becomes-blocked trigger again";
    EXPECT_EQ(members(players[1]), 1) << "the confirmation must not offer the blocks trigger again";
}

} // namespace
