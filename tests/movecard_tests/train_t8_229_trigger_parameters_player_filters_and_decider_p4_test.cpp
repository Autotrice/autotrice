/** @file train_t8_229_trigger_parameters_player_filters_and_decider_p4_test.cpp
 *  @brief OptionalDecider$ TriggeredAttackingPlayer / EnchantedController on the attack triggers and
 * CheckDefinedPlayer$ "an opponent of the attacker who is not attacked". Scripts are the real Forge lines of Curse of
 * Chaos, Farrel's Mantle and Suppressor Skyguard.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_spec.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

rules::TriggerSpec parseLine(const char *line)
{
    const auto script = rules::CardScript::parse(QString("Name:N\nTypes:Enchantment\n%1\n").arg(line));
    return rules::TriggerSpec::parse(script.faces[0].triggers[0]);
}

} // namespace

TEST(T8229DeciderP4Test, AttackersDeclaredNamesTheAttackingPlayerAsDecider)
{
    const rules::TriggerSpec spec = parseLine("T:Mode$ AttackersDeclared | Execute$ TrigDiscard | TriggerZones$ "
                                              "Battlefield | AttackedTarget$ Player.EnchantedBy "
                                              "| OptionalDecider$ TriggeredAttackingPlayer | TriggerDescription$ x");
    EXPECT_TRUE(spec.unsupported.isEmpty()) << spec.unsupported.join(",").toStdString();
    EXPECT_TRUE(spec.optional);
    EXPECT_EQ(spec.optionalDecider, rules::TriggerSpec::TriggerPlayer::TriggeredCardController);
}

TEST(T8229DeciderP4Test, AttackersDeclaredStillTakesYouAndRefusesOtherWords)
{
    const rules::TriggerSpec you = parseLine(
        "T:Mode$ AttackersDeclared | Execute$ TrigDiscard | TriggerZones$ Battlefield | OptionalDecider$ You");
    EXPECT_TRUE(you.unsupported.isEmpty());
    EXPECT_EQ(you.optionalDecider, rules::TriggerSpec::TriggerPlayer::Watcher);
    const rules::TriggerSpec other = parseLine(
        "T:Mode$ AttackersDeclared | Execute$ TrigDiscard | TriggerZones$ Battlefield | OptionalDecider$ Targeted");
    EXPECT_TRUE(other.unsupported.contains("trigger-param:AttackersDeclared.OptionalDecider"));
    // EnchantedController names the controller of an enchanted attacker: the batch mode has no such creature.
    const rules::TriggerSpec enchanted = parseLine("T:Mode$ AttackersDeclared | Execute$ TrigDiscard | "
                                                   "TriggerZones$ Battlefield | OptionalDecider$ EnchantedController");
    EXPECT_TRUE(enchanted.unsupported.contains("trigger-param:AttackersDeclared.OptionalDecider"));
}

TEST(T8229DeciderP4Test, AttackerUnblockedNamesTheEnchantedCreaturesController)
{
    const rules::TriggerSpec spec =
        parseLine("T:Mode$ AttackerUnblocked | ValidCard$ Creature.EnchantedBy | Execute$ FarrelDmg | OptionalDecider$ "
                  "EnchantedController | TriggerDescription$ x");
    EXPECT_TRUE(spec.unsupported.isEmpty()) << spec.unsupported.join(",").toStdString();
    EXPECT_TRUE(spec.optional);
    EXPECT_EQ(spec.optionalDecider, rules::TriggerSpec::TriggerPlayer::TriggeredCardController);
    const rules::TriggerSpec bad = parseLine(
        "T:Mode$ AttackerUnblocked | ValidCard$ Creature.EnchantedBy | Execute$ FarrelDmg | OptionalDecider$ Opponent");
    EXPECT_TRUE(bad.unsupported.contains("trigger-param:AttackerUnblocked.OptionalDecider"));
}

TEST(T8229DeciderP4Test, AnAttackedPlayerNeedsAnOpponentWhoIsNotAttacked)
{
    const rules::TriggerSpec spec =
        parseLine("T:Mode$ AttackersDeclared | AttackingPlayer$ Player | AttackedTarget$ You | CheckDefinedPlayer$ "
                  "Player.OpponentOf TriggeredAttackingPlayer+!Defending | TriggerZones$ Battlefield | Execute$ TrigS");
    EXPECT_TRUE(spec.unsupported.isEmpty()) << spec.unsupported.join(",").toStdString();
    EXPECT_EQ(spec.designation, rules::TriggerSpec::DesignationCondition::AttackerHasUnattackedOpponent);
}

TEST(T8229DeciderP4Test, OtherCheckDefinedPlayerFormsStayManual)
{
    const rules::TriggerSpec always = parseLine("T:Mode$ Always | TriggerZones$ Battlefield | CheckDefinedPlayer$ "
                                                "Player.IsRemembered+counters_Contract | Execute$ TrigS");
    EXPECT_FALSE(always.unsupported.isEmpty());
    const rules::TriggerSpec attackers = parseLine("T:Mode$ AttackersDeclared | AttackedTarget$ You | "
                                                   "CheckDefinedPlayer$ Player.Foo | Execute$ TrigS");
    EXPECT_TRUE(attackers.unsupported.contains("trigger-param:AttackersDeclared.CheckDefinedPlayer"));
}
