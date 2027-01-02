/** @file fix_4358_selector_params_test.cpp
 *  @brief #4358 review follow-ups: Defined refs in `blockedByValidThisTurn`, `AlternateCost$` offered as a second
 *         ability, block history (recording, effect-made blocks, `blockedValidThisTurn`, undo), `XColor$` payment and
 *         the `Imprint$` graveyard picks. The block and alternate-Equip cases run on the inline scripts below (the
 *         real Forge ones when FORGE_CARDSFOLDER is set); the rest need Forge.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_card_effects.h"
#include "game/server_cardzone.h"
#include "game/server_cast_options.h"
#include "game/server_combat.h"
#include "game/server_counter.h"
#include "game/server_effect_statics.h"
#include "game/server_game.h"
#include "game/server_mana.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
#include "game/server_rules_capabilities.h"
#include "game/server_turn_service.h"
#include "movecard_test_fixture.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QHash>
#include <QList>
#include <QProcessEnvironment>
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
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_query_card_support.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_card_support.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/attach_spec.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/cost.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/turn_history.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>
namespace
{

using movecard_test::LowestRng;
using movecard_test::QuietUserInterface;
using movecard_test::ScriptedServer;

QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + QLatin1Char('/') + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

/// The parts of the Forge scripts the server reads, so the key cases run without a cardsfolder.
const QHash<QString, QString> kInlineScripts = {
    {"g/grizzly_bears.txt", "Name:Grizzly Bears\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"w/walking_corpse.txt", "Name:Walking Corpse\nManaCost:1 B\nTypes:Creature Zombie\nPT:2/2\n"},
    {"w/wall_of_stone.txt", "Name:Wall of Stone\nManaCost:1 R R\nTypes:Creature Wall\nPT:0/8\nK:Defender\n"},
    {"g/glyph_of_reincarnation.txt",
     "Name:Glyph of Reincarnation\nManaCost:G\nTypes:Instant\n"
     "A:SP$ TargetOnly | ValidTgts$ Wall | ActivationPhases$ Main2->Cleanup | SubAbility$ DBDestroyAll\n"
     "SVar:DBDestroyAll:DB$ DestroyAll | ValidCards$ Creature.blockedByValidThisTurn ParentTarget | NoRegen$ True | "
     "RememberDestroyed$ True | SubAbility$ DBChoose\n"
     "SVar:DBChoose:DB$ ChooseCard | Defined$ You | Choices$ Creature.OwnedBy Player.Active | "
     "ChoiceZone$ Graveyard | Amount$ X | Mandatory$ True | SubAbility$ DBChangeZone\n"
     "SVar:DBChangeZone:DB$ ChangeZone | Defined$ ChosenCard | Origin$ Graveyard | Destination$ Battlefield | "
     "SubAbility$ DBCleanup\n"
     "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
     "SVar:X:Count$ValidGraveyard Creature.IsRemembered\n"},
    {"g/glyph_of_delusion.txt", "Name:Glyph of Delusion\nManaCost:U\nTypes:Instant\n"
                                "A:SP$ TargetOnly | ValidTgts$ Wall.blockedThisTurn | SubAbility$ DBPutCounter\n"
                                "SVar:DBPutCounter:DB$ PutCounter | CounterType$ GLYPH | CounterNum$ X | "
                                "ValidTgts$ Creature.blockedByValidThisTurn ParentTarget\n"
                                "SVar:X:Targeted$CardPower\n"},
    {"s/sorrows_path.txt",
     "Name:Sorrow's Path\nManaCost:no cost\nTypes:Land\n"
     "A:AB$ SwitchBlock | Cost$ T | TargetMin$ 2 | TargetMax$ 2 | ValidTgts$ Creature.blocking+OppCtrl | "
     "TargetsWithSameController$ True | DefinedAttacker$ Valid Creature.blockedByValidThisTurn Targeted | "
     "DefinedBlocker$ Targeted | RemoveFromCombat$ True\n"
     "T:Mode$ Taps | ValidCard$ Card.Self | TriggerZones$ Battlefield | Execute$ TrigDamage\n"
     "SVar:TrigDamage:DB$ DamageAll | ValidCards$ Creature.YouCtrl | ValidPlayers$ You | NumDmg$ 2\n"},
    {"t/time_to_reflect.txt",
     "Name:Time to Reflect\nManaCost:W\nTypes:Instant\n"
     "A:SP$ ChangeZone | ValidTgts$ Creature.blockedValidThisTurn Zombie,Creature.blockedByValidThisTurn Zombie | "
     "Origin$ Battlefield | Destination$ Exile\n"},
    {"g/giant_growth.txt", "Name:Giant Growth\nManaCost:G\nTypes:Instant\n"
                           "A:SP$ Pump | ValidTgts$ Creature | NumAtt$ +3 | NumDef$ +3\n"},
    {"b/bloodthorn_flail.txt",
     "Name:Bloodthorn Flail\nManaCost:B\nTypes:Artifact Equipment\n"
     "S:Mode$ Continuous | AffectedDefined$ Equipped | Affected$ Creature | AddPower$ 2 | AddToughness$ 1\n"
     "K:Equip:3:::AlternateCost$ Discard<1/Card>\n"},
};

/// The real script when FORGE_CARDSFOLDER has it, else the inline one (empty when there is neither).
QString script(const QString &file)
{
    const QString real = realScript(file);
    return real.isEmpty() ? kInlineScripts.value(file) : real;
}

#define SKIP_WITHOUT_FORGE()                                                                                           \
    if (realScript(QStringLiteral("g/grizzly_bears.txt")).isEmpty())                                                   \
    GTEST_SKIP() << "FORGE_CARDSFOLDER is not set"

/// File under the Forge cardsfolder, and the card's name.
const QList<QPair<QString, QString>> kRealScripts = {
    {"f/forest.txt", "Forest"},
    {"g/grizzly_bears.txt", "Grizzly Bears"},
    {"w/walking_corpse.txt", "Walking Corpse"},
    {"w/wall_of_stone.txt", "Wall of Stone"},
    {"g/glyph_of_reincarnation.txt", "Glyph of Reincarnation"},
    {"g/glyph_of_delusion.txt", "Glyph of Delusion"},
    {"s/sorrows_path.txt", "Sorrow's Path"},
    {"t/time_to_reflect.txt", "Time to Reflect"},
    {"g/giant_growth.txt", "Giant Growth"},
    {"c/consume_spirit.txt", "Consume Spirit"},
    {"i/invasion_of_gobakhan.txt", "Invasion of Gobakhan"},
    {"b/bloodthorn_flail.txt", "Bloodthorn Flail"},
    {"g/gavel_of_the_righteous.txt", "Gavel of the Righteous"},
    {"t/transmogrants_crown.txt", "Transmogrant's Crown"},
    {"b/bullseye_death_dealer.txt", "Bullseye, Death Dealer"},
    {"c/crystal_shard.txt", "Crystal Shard"},
    {"g/granite_shard.txt", "Granite Shard"},
    {"h/heartwood_shard.txt", "Heartwood Shard"},
    {"p/pearl_shard.txt", "Pearl Shard"},
    {"s/skeleton_shard.txt", "Skeleton Shard"},
    {"c/cemetery_illuminator.txt", "Cemetery Illuminator"},
    {"c/cemetery_protector.txt", "Cemetery Protector"},
    {"d/dermotaxi.txt", "Dermotaxi"},
    {"s/shadow_kin.txt", "Shadow Kin"},
    {"d/deadly_cover_up.txt", "Deadly Cover-Up"},
    {"a/analyze_the_pollen.txt", "Analyze the Pollen"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const auto &[file, name] : kRealScripts) {
        const int copies = name == QLatin1String("Forest") ? 20 : 4;
        for (int i = 0; i < copies; ++i) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class Fix4358Test : public movecard_test::MoveCardTestBase<2, LowestRng, QuietUserInterface, ScriptedServer>
{
protected:
    void SetUp() override
    {
        for (const auto &[file, name] : kRealScripts) {
            const QString text = script(file);
            if (!text.isEmpty()) {
                server.library.addScript(name, text);
            }
        }
        MoveCardTestBase::SetUp();
        startSeatedGame({.deck = makeDeck(), .automate = true});
        game->turn().setActivePhase(3);
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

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
                            return moved;
                        }
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static QStringList names(Server_Player *player, const char *where)
    {
        QStringList result;
        for (const Server_Card *card : zone(player, where)->getCards()) {
            result.append(card->getName());
        }
        return result;
    }

    static bool in(const Server_Card *card, const char *where)
    {
        return card->getZone() && card->getZone()->getName() == QLatin1String(where);
    }

    static void setPool(Server_Player *player, const QString &name, int value)
    {
        for (Server_Counter *c : player->getCounters()) {
            if (c->getName() == name) {
                c->setCount(value);
                return;
            }
        }
        ADD_FAILURE() << "no counter " << name.toStdString();
    }

    static void arrow(Server_Player *player, const Server_Card *spell, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(player->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->cmdCreateArrow(cmd, rc, ges), Response::RespOk);
    }

    static Response::ResponseCode resolve(Server_Player *player, const Server_Card *card)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->CopyFrom(cmd);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->processGameCommand(command, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static Response::ResponseCode activate(Server_Player *player, const Server_Card *source, int index)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
        cmd->set_card_id(source->getId());
        cmd->set_ability_index(index);
        cmd->set_pay_cost(true);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->processGameCommand(command, rc, ges);
    }

    /// Answers every open prompt with as many of its options as it takes.
    void answerPrompts()
    {
        for (int i = 0; i < 12 && game->getPendingResolve(); ++i) {
            const PendingResolve *prompt = game->getPendingResolve();
            Command_PromptResponse cmd;
            cmd.set_prompt_id(prompt->promptId);
            const int picks = qMin<int>(prompt->spec.options.size(), qMax(1, prompt->spec.max));
            for (int option = 0; option < picks; ++option) {
                cmd.add_option(option);
            }
            ResponseContainer rc(0);
            GameEventStorage ges;
            const Response::ResponseCode code = players[0]->cmdPromptResponse(cmd, rc, ges);
            if (code != Response::RespOk) {
                ADD_FAILURE() << "prompt not answered " << int(code);
                return;
            }
        }
    }

    void declareAttacker(const Server_Card *attacker, int defender = 1, int defenderCard = -1)
    {
        game->turn().setActivePhase(5);
        Command_DeclareAttacker decl;
        decl.set_card_id(attacker->getId());
        decl.set_defender_player_id(defender);
        decl.set_defender_card_id(defenderCard);
        decl.set_force(true);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdDeclareAttacker(decl, rc, ges), Response::RespOk);
        confirm(players[0], Command_ConfirmCombat::ATTACKERS);
        game->turn().setActivePhase(6);
    }

    static void confirm(Server_Player *player, Command_ConfirmCombat::Step step)
    {
        Command_ConfirmCombat cmd;
        cmd.set_step(step);
        cmd.set_force(true);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(player->cmdConfirmCombat(cmd, rc, ges), Response::RespOk);
    }

    void block(const Server_Card *blocker, const Server_Card *attacker)
    {
        Command_DeclareBlocker cmd;
        cmd.set_card_id(blocker->getId());
        cmd.set_attacker_player_id(0);
        cmd.set_attacker_card_id(attacker->getId());
        cmd.set_force(true);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[1]->cmdDeclareBlocker(cmd, rc, ges), Response::RespOk);
        confirm(players[1], Command_ConfirmCombat::BLOCKERS);
    }

    static int pairsRecorded(const Server_Game *game)
    {
        int total = 0;
        const auto history = game->getTurnHistory();
        for (const auto &pairs : history->blockPairsByCombat) {
            total += pairs.size();
        }
        return total;
    }

    static rules::CardFace face(const QString &file)
    {
        return rules::CardScript::parse(script(file)).faces.first();
    }

    /// The activation costs of @p file's activated abilities (equip included), in menu order.
    static QStringList costs(const QString &file)
    {
        QStringList result;
        const rules::CardFace f = face(file);
        rules::ScriptAbility ability;
        for (int i = 0; rules::AttachSpec::activatedAbility(f, i, ability); ++i) {
            result.append(ability.param(QStringLiteral("Cost")));
        }
        return result;
    }

    static QStringList reasons(const QString &file)
    {
        const rules::CardFace f = face(file);
        const rules::FaceSupport support = rules::checkSupport(f);
        QStringList result = support.vetoReasons;
        for (const auto &ability : support.abilities) {
            result += ability.reasons;
        }
        for (const auto &keyword : support.keywordLines) {
            result += keyword.reasons;
        }
        return result;
    }
};

TEST_F(Fix4358Test, BlocksAreRecordedAsPairs)
{
    Server_Card *attacker = put(players[0], "Grizzly Bears");
    Server_Card *blocker = put(players[1], "Wall of Stone");
    ASSERT_TRUE(attacker && blocker);
    declareAttacker(attacker);
    EXPECT_EQ(pairsRecorded(game), 0);
    block(blocker, attacker);
    EXPECT_EQ(pairsRecorded(game), 1);
    EXPECT_FALSE(game->getTurnHistory()->attackers.first().attackedBattle);
}

TEST_F(Fix4358Test, AttackingABattleIsRecorded)
{
    SKIP_WITHOUT_FORGE();
    Server_Card *attacker = put(players[0], "Grizzly Bears");
    Server_Card *battle = put(players[1], "Invasion of Gobakhan");
    ASSERT_TRUE(attacker && battle);
    declareAttacker(attacker, 1, battle->getId());
    ASSERT_EQ(game->getTurnHistory()->attackers.size(), 1);
    EXPECT_TRUE(game->getTurnHistory()->attackers.first().attackedBattle);
}

TEST_F(Fix4358Test, GlyphOfReincarnationDestroysWhatItsWallBlocked)
{
    Server_Card *attacker = put(players[0], "Grizzly Bears");
    Server_Card *bystander = put(players[0], "Walking Corpse");
    Server_Card *wall = put(players[1], "Wall of Stone");
    ASSERT_TRUE(attacker && bystander && wall);
    declareAttacker(attacker);
    block(wall, attacker);
    game->turn().setActivePhase(9); // the second main phase, after the combat record of the board is gone
    Server_Card *glyph = put(players[1], "Glyph of Reincarnation", ZoneNames::STACK);
    ASSERT_NE(glyph, nullptr);
    arrow(players[1], glyph, wall);
    ASSERT_EQ(resolve(players[1], glyph), Response::RespOk);
    answerPrompts();
    // One creature card back for the one that died, under its owner's control (the Oracle text), not the caster's.
    EXPECT_TRUE(names(players[0], ZoneNames::TABLE).contains("Grizzly Bears"));
    EXPECT_FALSE(names(players[0], ZoneNames::GRAVE).contains("Grizzly Bears"));
    EXPECT_FALSE(names(players[1], ZoneNames::TABLE).contains("Grizzly Bears"));
    EXPECT_TRUE(in(bystander, ZoneNames::TABLE));
    EXPECT_TRUE(in(wall, ZoneNames::TABLE));
}

TEST_F(Fix4358Test, ParentTargetOutsideDestroyAllIsUnsupportedNotASilentNo)
{
    EXPECT_FALSE(reasons("g/glyph_of_delusion.txt").isEmpty());
    if (!realScript(QStringLiteral("s/sewers_of_estark.txt")).isEmpty()) {
        EXPECT_FALSE(reasons("s/sewers_of_estark.txt").isEmpty());
    }
}

TEST_F(Fix4358Test, GlyphOfDelusionStaysWithThePlayers)
{
    Server_Card *attacker = put(players[0], "Grizzly Bears");
    Server_Card *wall = put(players[1], "Wall of Stone");
    ASSERT_TRUE(attacker && wall);
    declareAttacker(attacker);
    block(wall, attacker);
    Server_Card *glyph = put(players[1], "Glyph of Delusion", ZoneNames::STACK);
    ASSERT_NE(glyph, nullptr);
    arrow(players[1], glyph, wall);
    Command_ResolveCard cmd;
    cmd.set_card_id(glyph->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    // Manual: the resolve is refused with a reason, and the spell stays on the stack for the players.
    EXPECT_EQ(players[1]->cmdResolveCard(cmd, rc, ges), Response::RespContextError);
    QString refusal;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext) &&
            event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
            refusal = QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
        }
    }
    EXPECT_TRUE(refusal.contains("by hand")) << refusal.toStdString();
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(in(glyph, ZoneNames::STACK));
    EXPECT_TRUE(in(attacker, ZoneNames::TABLE));
    EXPECT_TRUE(attacker->getCounters().isEmpty());
    EXPECT_TRUE(wall->getCounters().isEmpty());
}

/// Two Walls of Stone of players[0] attack, players[1]'s Bears blocks the first and their Walking Corpse the second,
/// and Sorrow's Path switches the two blockers.
class Fix4358SorrowsPathTest : public Fix4358Test
{
protected:
    Server_Card *left = nullptr, *right = nullptr, *first = nullptr, *second = nullptr;

    void switchBlockers()
    {
        Server_Card *path = put(players[0], "Sorrow's Path");
        left = put(players[0], "Wall of Stone");
        right = put(players[0], "Wall of Stone");
        first = put(players[1], "Grizzly Bears");
        second = put(players[1], "Walking Corpse");
        ASSERT_TRUE(path && left && right && first && second);
        game->turn().setActivePhase(5);
        ResponseContainer rc(0);
        GameEventStorage ges;
        for (const Server_Card *attacker : {left, right}) {
            Command_DeclareAttacker decl;
            decl.set_card_id(attacker->getId());
            decl.set_defender_player_id(1);
            decl.set_defender_card_id(-1);
            decl.set_force(true);
            ASSERT_EQ(players[0]->cmdDeclareAttacker(decl, rc, ges), Response::RespOk);
        }
        confirm(players[0], Command_ConfirmCombat::ATTACKERS);
        game->turn().setActivePhase(6);
        for (const auto &[blocker, attacker] : {std::pair{first, left}, std::pair{second, right}}) {
            Command_DeclareBlocker decl;
            decl.set_card_id(blocker->getId());
            decl.set_attacker_player_id(0);
            decl.set_attacker_card_id(attacker->getId());
            decl.set_force(true);
            ASSERT_EQ(players[1]->cmdDeclareBlocker(decl, rc, ges), Response::RespOk);
        }
        confirm(players[1], Command_ConfirmCombat::BLOCKERS);
        ASSERT_EQ(pairsRecorded(game), 2);

        ASSERT_EQ(activate(players[0], path, 0), Response::RespOk);
        // The ability, and above it the Path's own "becomes tapped" trigger, which resolves first.
        ASSERT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 2);
        const Server_Card *ability = zone(players[0], ZoneNames::STACK)->getCards().first();
        arrow(players[0], ability, first);
        arrow(players[0], ability, second);
        ASSERT_EQ(resolve(players[0], zone(players[0], ZoneNames::STACK)->getCards().last()), Response::RespOk);
        answerPrompts();
        ASSERT_EQ(resolve(players[0], ability), Response::RespOk);
    }

    QList<QPair<int, int>> blockersOf(const Server_Card *attacker) const
    {
        QList<QPair<int, int>> result;
        const CombatAttack *attack = game->getCombat().findAttack(0, attacker->getId());
        EXPECT_NE(attack, nullptr);
        if (attack) {
            for (const auto &entry : attack->blockers) {
                result.append(entry);
            }
        }
        return result;
    }
};

TEST_F(Fix4358SorrowsPathTest, SwitchesTheBlockers)
{
    EXPECT_TRUE(reasons("s/sorrows_path.txt").isEmpty()) << reasons("s/sorrows_path.txt").join(", ").toStdString();
    ASSERT_NO_FATAL_FAILURE(switchBlockers());
    EXPECT_TRUE(blockersOf(left).contains({1, second->getId()}));
    EXPECT_FALSE(blockersOf(left).contains({1, first->getId()}));
    EXPECT_TRUE(blockersOf(right).contains({1, first->getId()}));
    EXPECT_FALSE(blockersOf(right).contains({1, second->getId()}));
    EXPECT_EQ(pairsRecorded(game), 4); // both the declared blocks and the switched ones happened this turn
}

// The left Wall was blocked by the Zombie only through the switch.
TEST_F(Fix4358SorrowsPathTest, ABlockMadeByAnEffectIsSeenByBlockedThisTurn)
{
    ASSERT_NO_FATAL_FAILURE(switchBlockers());
    game->turn().setActivePhase(9);
    Server_Card *reflect = put(players[0], "Time to Reflect", ZoneNames::STACK);
    ASSERT_NE(reflect, nullptr);
    arrow(players[0], reflect, left);
    ASSERT_EQ(resolve(players[0], reflect), Response::RespOk);
    answerPrompts();
    EXPECT_EQ(names(players[0], ZoneNames::EXILE).count("Wall of Stone"), 1);
}

TEST_F(Fix4358SorrowsPathTest, UndoingTheSwitchForgetsItsBlocks)
{
    ASSERT_NO_FATAL_FAILURE(switchBlockers());
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(pairsRecorded(game), 2);
    EXPECT_TRUE(blockersOf(left).contains({1, first->getId()}));
    EXPECT_TRUE(blockersOf(right).contains({1, second->getId()}));
}

TEST_F(Fix4358Test, BlockedValidThisTurnIsAnsweredFromHistory)
{
    Server_Card *attacker = put(players[0], "Walking Corpse");
    Server_Card *blocker = put(players[1], "Wall of Stone");
    Server_Card *bystander = put(players[1], "Grizzly Bears");
    ASSERT_TRUE(attacker && blocker && bystander);
    declareAttacker(attacker);
    block(blocker, attacker);
    game->turn().setActivePhase(9);
    Server_Card *miss = put(players[0], "Time to Reflect", ZoneNames::STACK);
    ASSERT_NE(miss, nullptr);
    arrow(players[0], miss, bystander);
    resolve(players[0], miss);
    answerPrompts();
    EXPECT_TRUE(in(bystander, ZoneNames::TABLE));
    Server_Card *hit = put(players[0], "Time to Reflect", ZoneNames::STACK);
    ASSERT_NE(hit, nullptr);
    arrow(players[0], hit, blocker);
    ASSERT_EQ(resolve(players[0], hit), Response::RespOk);
    answerPrompts();
    EXPECT_TRUE(names(players[1], ZoneNames::EXILE).contains("Wall of Stone"));
}

// A resolve from before blocks is undone after them: the block record stays.
TEST_F(Fix4358Test, UndoingAResolveKeepsTheBlockRecord)
{
    Server_Card *attacker = put(players[0], "Grizzly Bears");
    Server_Card *blocker = put(players[1], "Wall of Stone");
    ASSERT_TRUE(attacker && blocker);
    declareAttacker(attacker);
    Server_Card *growth = put(players[0], "Giant Growth", ZoneNames::STACK);
    ASSERT_NE(growth, nullptr);
    arrow(players[0], growth, attacker);
    ASSERT_EQ(resolve(players[0], growth), Response::RespOk);
    block(blocker, attacker);
    ASSERT_EQ(pairsRecorded(game), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(pairsRecorded(game), 1);
    EXPECT_FALSE(game->getTurnHistory()->blockersByCombat.isEmpty());
}

TEST_F(Fix4358Test, XColorManaIsPaidFromItsColourOnly)
{
    SKIP_WITHOUT_FORGE();
    Server_Card *spell = put(players[0], "Consume Spirit", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    auto pay = [&](int x, int b, int g) {
        setPool(players[0], "b", b);
        setPool(players[0], "g", g);
        Command_PayCost cmd;
        cmd.set_card_id(spell->getId());
        cmd.set_x(x);
        ResponseContainer rc(0);
        GameEventStorage ges;
        players[0]->cmdPayCost(cmd, rc, ges);
        auto *response = dynamic_cast<Response_PayCost *>(rc.getResponseExtension());
        return response && response->paid();
    };
    EXPECT_FALSE(pay(1001, 3, 3));
    EXPECT_FALSE(pay(2, 2, 2)) << "X is two black mana, plus the printed {B}";
    EXPECT_TRUE(pay(2, 3, 1));
    EXPECT_EQ(spell->getXPaid(), 2);
}

TEST_F(Fix4358Test, AlternateCostIsASecondAbilityOnEveryCard)
{
    SKIP_WITHOUT_FORGE();
    for (const char *file : {"b/bloodthorn_flail.txt", "g/gavel_of_the_righteous.txt", "t/transmogrants_crown.txt",
                             "b/bullseye_death_dealer.txt", "c/crystal_shard.txt", "g/granite_shard.txt",
                             "h/heartwood_shard.txt", "p/pearl_shard.txt", "s/skeleton_shard.txt"}) {
        const QString script = realScript(file);
        const QString alternate =
            script.section(QLatin1String("AlternateCost$ "), 1).section(QLatin1Char('\n'), 0, 0).section(" |", 0, 0);
        ASSERT_FALSE(alternate.isEmpty()) << file;
        const QStringList offered = costs(file);
        ASSERT_EQ(offered.size(), 2) << file;
        EXPECT_EQ(offered.last(), alternate.trimmed()) << file;
        EXPECT_NE(offered.first(), offered.last()) << file;
        const QStringList why = reasons(file);
        if (QString::fromLatin1(file).contains("gavel")) {
            EXPECT_EQ(why, QStringList{"keyword:Equip.cost"}) << why.join(", ").toStdString();
        } else {
            EXPECT_TRUE(why.isEmpty()) << file << ": " << why.join(", ").toStdString();
        }
    }
}

TEST_F(Fix4358Test, BloodthornFlailEquipsForADiscard)
{
    Server_Card *flail = put(players[0], "Bloodthorn Flail");
    Server_Card *bear = put(players[0], "Grizzly Bears");
    ASSERT_TRUE(flail && bear);
    put(players[0], "Forest", ZoneNames::HAND);
    const int hand = zone(players[0], ZoneNames::HAND)->getCards().size();
    ASSERT_EQ(activate(players[0], flail, 1), Response::RespOk);
    const QList<Server_Card *> stack = zone(players[0], ZoneNames::STACK)->getCards();
    ASSERT_EQ(stack.size(), 1);
    Command_PayCost pay;
    pay.set_card_id(stack.first()->getId());
    GameCommand command;
    command.MutableExtension(Command_PayCost::ext)->CopyFrom(pay);
    ResponseContainer rc(0);
    GameEventStorage ges;
    players[0]->processGameCommand(command, rc, ges);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "which card to discard";
    answerPrompts();
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), hand - 1);
    arrow(players[0], stack.first(), bear);
    ASSERT_EQ(resolve(players[0], stack.first()), Response::RespOk);
    EXPECT_EQ(flail->getParentCard(), bear);
}

TEST_F(Fix4358Test, SkeletonShardTakesItsColouredAlternateCost)
{
    SKIP_WITHOUT_FORGE();
    Server_Card *shard = put(players[0], "Skeleton Shard");
    Server_Card *corpse = put(players[0], "Walking Corpse", ZoneNames::GRAVE);
    ASSERT_TRUE(shard && corpse);
    setPool(players[0], "b", 1);
    ASSERT_EQ(activate(players[0], shard, 1), Response::RespOk);
    answerPrompts();
    EXPECT_TRUE(shard->getTapped());
}

TEST_F(Fix4358Test, CemeteryIlluminatorImprintsThePickFromAGraveyard)
{
    SKIP_WITHOUT_FORGE();
    ASSERT_NE(put(players[1], "Grizzly Bears", ZoneNames::GRAVE), nullptr);
    Server_Card *illuminator = put(players[0], "Cemetery Illuminator", ZoneNames::STACK);
    ASSERT_NE(illuminator, nullptr);
    ASSERT_EQ(resolve(players[0], illuminator), Response::RespOk);
    const QList<Server_Card *> stack = zone(players[0], ZoneNames::STACK)->getCards();
    ASSERT_EQ(stack.size(), 1) << "the enters trigger";
    ASSERT_EQ(resolve(players[0], stack.first()), Response::RespOk);
    answerPrompts();
    EXPECT_TRUE(names(players[1], ZoneNames::EXILE).contains("Grizzly Bears"));
    ASSERT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().first()->getImprintedCards().size(), 1);
}

TEST_F(Fix4358Test, ImprintGraveyardPicksAreAutomated)
{
    SKIP_WITHOUT_FORGE();
    for (const char *file : {"c/cemetery_illuminator.txt", "c/cemetery_protector.txt", "d/deadly_cover_up.txt",
                             "a/analyze_the_pollen.txt"}) {
        EXPECT_TRUE(reasons(file).isEmpty()) << file << ": " << reasons(file).join(", ").toStdString();
    }
}

TEST_F(Fix4358Test, DeadlyCoverUpSearchesTheExiledCardsOwner)
{
    SKIP_WITHOUT_FORGE();
    ASSERT_NE(put(players[0], "Wall of Stone", ZoneNames::GRAVE), nullptr);
    ASSERT_NE(put(players[0], "Wall of Stone", ZoneNames::GRAVE), nullptr);
    ASSERT_NE(put(players[1], "Grizzly Bears", ZoneNames::GRAVE), nullptr);
    ASSERT_NE(put(players[1], "Grizzly Bears", ZoneNames::HAND), nullptr);
    Server_Card *spell = put(players[0], "Deadly Cover-Up", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    setPool(players[0], "b", 5);
    Command_PayCost pay;
    pay.set_card_id(spell->getId());
    pay.set_kicks(1);
    GameCommand command;
    command.MutableExtension(Command_PayCost::ext)->CopyFrom(pay);
    ResponseContainer rc(0);
    GameEventStorage ges;
    players[0]->processGameCommand(command, rc, ges);
    answerPrompts();
    const int hand = zone(players[1], ZoneNames::HAND)->getCards().size();
    const int bearsInHand = names(players[1], ZoneNames::HAND).count("Grizzly Bears");
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    answerPrompts();
    EXPECT_FALSE(names(players[1], ZoneNames::GRAVE).contains("Grizzly Bears"));
    EXPECT_FALSE(names(players[1], ZoneNames::HAND).contains("Grizzly Bears"));
    EXPECT_FALSE(names(players[1], ZoneNames::DECK).contains("Grizzly Bears"));
    // One card drawn for each exiled from their hand.
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), hand) << bearsInHand;
}

} // namespace
