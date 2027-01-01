/** @file train_t5a_tgt_constraints_b_test.cpp
 *  @brief t5a-tgt-constraints-b: the target keys the shared target reader enforces are judged once, for every API,
 *         not per effect: TargetingPlayer$ / TargetingPlayerControls$, TargetsWithDefinedController$,
 *         TargetsWithSameController$ / TargetsWithDifferentControllers$ / TargetsForEachPlayer$ and TargetUnique$.
 *         Constraints the server does not read yet (WithTotalCMC$, Radiance$, TargetsAtRandom$, ...) still keep
 *         their link manual. Made-up scripts only.
 *  @ingroup Tests
 */

#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

using namespace rules;

namespace
{

QString head()
{
    return QStringLiteral("Name:Test\nManaCost:B\nTypes:Sorcery\n");
}

FaceSupport check(const QString &text)
{
    return checkSupport(CardScript::parse(text).faces[0]);
}

/// Every reason the face reports: the static/replacement vetoes and each ability's own.
QStringList reasons(const QString &text)
{
    const FaceSupport support = check(text);
    QStringList out = support.vetoReasons;
    for (const AbilitySupport &ability : support.abilities) {
        out.append(ability.reasons);
    }
    return out;
}

bool supported(const QString &text)
{
    const FaceSupport support = check(text);
    if (!support.vetoReasons.isEmpty() || support.abilities.isEmpty()) {
        return false;
    }
    for (const AbilitySupport &ability : support.abilities) {
        if (!ability.supported) {
            return false;
        }
    }
    return true;
}

void expectSupported(const QString &text)
{
    EXPECT_TRUE(supported(text)) << text.toStdString() << " -> " << reasons(text).join(", ").toStdString();
}

} // namespace

// S1a2: TargetingPlayer$ is read by the shared pick prompt, so every targeted effect may carry it, not only the
// six the old per-API list named.
TEST(T5TgtConstraintsB, TargetingPlayerIsReadForEveryTargetedApi)
{
    expectSupported(head() + QStringLiteral("A:SP$ TargetOnly | ValidTgts$ Creature | "
                                            "TargetingPlayer$ Player.Opponent\n"));
    expectSupported(head() + QStringLiteral("A:SP$ Pump | ValidTgts$ Creature | NumAtt$ +1 | NumDef$ +1 | "
                                            "TargetingPlayer$ Player.Opponent\n"));
    expectSupported(head() + QStringLiteral("A:SP$ ChangeZone | ValidTgts$ Creature | Origin$ Graveyard | "
                                            "Destination$ Hand | TargetingPlayer$ Player.Opponent\n"));
    expectSupported(head() + QStringLiteral("A:SP$ Tap | ValidTgts$ Creature | TargetingPlayer$ Player.Opponent\n"));
}

// TargetingPlayerControls$ True is the picker's "only what you control"; any other value (or no TargetingPlayer$)
// names a pick the reader cannot make.
TEST(T5TgtConstraintsB, TargetingPlayerControlsNeedsATrueFlagAndAPicker)
{
    expectSupported(head() + QStringLiteral("A:SP$ Tap | ValidTgts$ Creature | TargetingPlayer$ Player.Opponent | "
                                            "TargetingPlayerControls$ True\n"));
    EXPECT_FALSE(
        supported(head() + QStringLiteral("A:SP$ Tap | ValidTgts$ Creature | "
                                          "TargetingPlayer$ Player.Opponent | TargetingPlayerControls$ False\n")));
    EXPECT_FALSE(
        supported(head() + QStringLiteral("A:SP$ Tap | ValidTgts$ Creature | TargetingPlayerControls$ True\n")));
}

// The picker is a player form the same resolver reads: a trigger's player works wherever the trigger supplies it.
TEST(T5TgtConstraintsB, TargetingPlayerReadsTheTriggersPlayer)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:B\nTypes:Enchantment\n"
                                        "T:Mode$ Phase | Phase$ Upkeep | Execute$ Trig | TriggerDescription$ x\n"
                                        "SVar:Trig:DB$ ChangeZone | ValidTgts$ Creature | Origin$ Graveyard | "
                                        "Destination$ Hand | TargetingPlayer$ TriggeredPlayer\n");
    expectSupported(text);
}

// A form the player resolver does not know stays manual: ParentTargetedController is not a PlayerSpec form.
TEST(T5TgtConstraintsB, TargetingPlayerUnknownFormStaysManual)
{
    const QStringList why = reasons(head() + QStringLiteral("A:SP$ TargetOnly | ValidTgts$ Creature | "
                                                            "TargetingPlayer$ ParentTargetedController\n"));
    EXPECT_TRUE(why.contains(QStringLiteral("param:TargetOnly.TargetingPlayer"))) << why.join(", ").toStdString();
}

// TargetsWithDefinedController$ names the player an earlier target's controller, read by the shared target reader
// for every targeting effect (not only ChangeZone, which checks its own).
TEST(T5TgtConstraintsB, TargetsWithDefinedControllerReadsAChainTarget)
{
    expectSupported(head() + QStringLiteral("A:SP$ Destroy | ValidTgts$ Creature | SubAbility$ DB\n"
                                            "SVar:DB:DB$ TargetOnly | ValidTgts$ Artifact | "
                                            "TargetsWithDefinedController$ TargetedController\n"));
    expectSupported(head() + QStringLiteral("A:SP$ Destroy | ValidTgts$ Creature | SubAbility$ DB\n"
                                            "SVar:DB:DB$ DealDamage | ValidTgts$ Artifact | NumDmg$ 2 | "
                                            "TargetsWithDefinedController$ TargetedController\n"));
}

// TargetsForEachPlayer$ is one target per player: the shared reader enforces it as different controllers, so it is
// judged wherever the effect may take several targets, not only for the built-in ones.
TEST(T5TgtConstraintsB, TargetsForEachPlayerIsReadByFamilyEffects)
{
    expectSupported(head() + QStringLiteral("A:SP$ Assimilate | TgtZone$ Graveyard | "
                                            "ValidTgts$ Creature.OppOwn | TargetMin$ 0 | TargetMax$ 4 | "
                                            "TargetsForEachPlayer$ True\n"));
    expectSupported(head() + QStringLiteral("A:SP$ CopyPermanent | ValidTgts$ Creature | TargetMin$ 0 | "
                                            "TargetMax$ 4 | TargetsForEachPlayer$ True\n"));
    expectSupported(head() + QStringLiteral("A:SP$ Play | ValidTgts$ Instant.OppCtrl | TgtZone$ Graveyard | "
                                            "ValidSA$ Spell | WithoutManaCost$ True | TargetsForEachPlayer$ True\n"));
}

// TargetsWithSameController$ / TargetsWithDifferentControllers$ / TargetUnique$ are enforced when the targets are
// read, so they are no longer tied to the built-in multi-target list.
TEST(T5TgtConstraintsB, SharedControllerKeysAreJudgedForEveryApi)
{
    expectSupported(head() + QStringLiteral("A:SP$ GainControl | ValidTgts$ Creature | "
                                            "TargetsWithDifferentControllers$ True\n"));
    expectSupported(head() + QStringLiteral("A:SP$ GainControl | ValidTgts$ Creature | "
                                            "TargetsWithSameController$ True\n"));
    expectSupported(head() + QStringLiteral("A:SP$ Tap | ValidTgts$ Creature | TargetUnique$ True\n"));
}

// Constraints the shared target reader does not enforce yet keep the link manual (listed in the PR as still manual).
TEST(T5TgtConstraintsB, UnreadTargetConstraintsStayManual)
{
    const auto blocked = [](const QString &line, const QString &reason) {
        const QString text = head() + line + QLatin1Char('\n');
        const QStringList why = reasons(text);
        EXPECT_TRUE(why.contains(reason)) << line.toStdString() << " -> " << why.join(", ").toStdString();
    };
    blocked(QStringLiteral("A:SP$ ChangeZone | ValidTgts$ Creature | Origin$ Graveyard | Destination$ Battlefield | "
                           "WithTotalCMC$ 4"),
            QStringLiteral("param:ChangeZone.WithTotalCMC"));
    // TargetsWithSameCreatureType on a targeted ChangeZone is enforced by the zone handler (t6-tgt-constraints-b).
    expectSupported(head() + QStringLiteral("A:SP$ ChangeZone | ValidTgts$ Creature | Origin$ Graveyard | "
                                            "Destination$ Hand | TargetsWithSameCreatureType$ True | "
                                            "TargetMin$ 2 | TargetMax$ 2\n"));
    // Radiance$ True is read now (t8-099): the server spreads the chosen target before any effect runs.
    expectSupported(head() + QStringLiteral("A:SP$ Pump | ValidTgts$ Creature | NumAtt$ +1 | NumDef$ +1 | "
                                            "Radiance$ True\n"));
    blocked(QStringLiteral("A:SP$ Pump | ValidTgts$ Creature | NumAtt$ +1 | NumDef$ +1 | Radiance$ False"),
            QStringLiteral("param:Pump.Radiance"));
    // TargetsAtRandom$ is read now (t5a-tgt-constraints-a): the server picks the targets itself.
    expectSupported(head() + QStringLiteral("A:SP$ DealDamage | ValidTgts$ Player.Opponent | NumDmg$ 5 | "
                                            "TargetsAtRandom$ True\n"));
    // MaxTotalTargetCMC on Destroy is read now (t8-130): the Destroy arm enforces the cap at plan time.
    expectSupported(head() + QStringLiteral("A:SP$ Destroy | ValidTgts$ Creature | TargetMin$ 0 | TargetMax$ 4 | "
                                            "MaxTotalTargetCMC$ 6\n"));
    // TargetValidTargeting$ on a copied spell is read now (#2686); a filter the selector reader can't judge is not.
    expectSupported(head() + QStringLiteral("A:SP$ CopySpellAbility | ValidTgts$ Instant,Sorcery | "
                                            "TargetType$ Spell | TargetValidTargeting$ You\n"));
    blocked(QStringLiteral("A:SP$ CopySpellAbility | ValidTgts$ Instant,Sorcery | TargetType$ Spell | "
                           "TargetValidTargeting$ Creature.Nowhere"),
            QStringLiteral("param:CopySpellAbility.TargetValidTargeting"));
}
