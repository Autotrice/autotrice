/** @file train_t8_611_remembered_objects_across_a_chain_test.cpp
 *  @brief t8-611: a gate on the card an activated or spell cost sacrificed. Uses made-up scripts only.
 *  @ingroup Tests
 */

#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

QStringList reasonsOf(const QString &script)
{
    const rules::CardScript card = rules::CardScript::parse(script);
    const rules::FaceSupport support = rules::checkSupport(card.faces[0]);
    QStringList all;
    for (const rules::AbilitySupport &entry : support.abilities) {
        all.append(entry.reasons);
    }
    return all;
}

QString spell(const QString &cost, const QString &gate)
{
    return QStringLiteral("Name:Test Burn\nTypes:Instant\n"
                          "A:SP$ DealDamage | Cost$ %1 | ValidTgts$ Any | NumDmg$ 4 | SubAbility$ DBGain\n"
                          "SVar:DBGain:DB$ GainLife | %2 | LifeAmount$ 4\n")
        .arg(cost, gate);
}

} // namespace

TEST(T8_611Sacrificed, SpellCostWithAnyPermanentSacrificeIsRead)
{
    const QStringList reasons =
        reasonsOf(spell(QStringLiteral("1 R W Sac<1/Permanent>"),
                        QStringLiteral("ConditionDefined$ Sacrificed | ConditionPresent$ Artifact")));
    EXPECT_FALSE(reasons.contains(QStringLiteral("defined:Sacrificed"))) << reasons.join(",").toStdString();
}

TEST(T8_611Sacrificed, SpellCostWithAnEitherOrSacrificeIsRead)
{
    const QStringList reasons =
        reasonsOf(spell(QStringLiteral("B Sac<1/Artifact;Creature/artifact or creature>"),
                        QStringLiteral("ConditionDefined$ Sacrificed | ConditionPresent$ Vehicle")));
    EXPECT_FALSE(reasons.contains(QStringLiteral("defined:Sacrificed"))) << reasons.join(",").toStdString();
}

TEST(T8_611Sacrificed, ModifiedCreatureSacrificeIsRead)
{
    const QStringList reasons =
        reasonsOf(spell(QStringLiteral("B Sac<1/Creature/creature or sacrifice a modified creature>"),
                        QStringLiteral("ConditionDefined$ Sacrificed | ConditionPresent$ Card.modified")));
    EXPECT_FALSE(reasons.contains(QStringLiteral("defined:Sacrificed"))) << reasons.join(",").toStdString();
}

TEST(T8_611Sacrificed, NoSacrificeCostStillRefuses)
{
    const QStringList reasons = reasonsOf(
        spell(QStringLiteral("1 R"), QStringLiteral("ConditionDefined$ Sacrificed | ConditionPresent$ Artifact")));
    EXPECT_TRUE(reasons.contains(QStringLiteral("defined:Sacrificed")));
}

TEST(T8_611RememberDrawn, OthersDrawAfterTheCastersOwnDrawStaysManual)
{
    const QStringList reasons = reasonsOf(QStringLiteral(
        "Name:Test Riches\nTypes:Sorcery\n"
        "A:SP$ Draw | Defined$ You | NumCards$ 1 | SubAbility$ DBDraw | RememberDrawn$ AllReplaced\n"
        "SVar:DBDraw:DB$ Draw | Defined$ Player.Other | OptionalDecider$ True | NumCards$ 1 | RememberDrawn$ "
        "AllReplaced | "
        "SubAbility$ DBImm\n"
        "SVar:DBImm:DB$ ImmediateTrigger | Execute$ TrigDamage | TriggerAmount$ Remembered$Amount | SubAbility$ "
        "DBCleanup\n"
        "SVar:TrigDamage:DB$ DealDamage | ValidTgts$ Player.Opponent | NumDmg$ 5 | TargetsAtRandom$ True\n"
        "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"));
    // The server plans one reflexive trigger, not one per card drawn (CR 603.2c), and the planner's library reads
    // don't follow a first draw, so a second RememberDrawn draw stays manual.
    EXPECT_TRUE(reasons.contains(QStringLiteral("param:Draw.RememberDrawn")));
}

TEST(T8_611RememberDrawn, TwoDrawsFromTheSamePlayerStayManual)
{
    const QStringList reasons = reasonsOf(QStringLiteral(
        "Name:Test Twice\nTypes:Sorcery\n"
        "A:SP$ Draw | Defined$ You | NumCards$ 1 | SubAbility$ DBDraw | RememberDrawn$ True\n"
        "SVar:DBDraw:DB$ Draw | Defined$ You | NumCards$ 1 | RememberDrawn$ True | SubAbility$ DBCleanup\n"
        "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"));
    EXPECT_TRUE(reasons.contains(QStringLiteral("param:Draw.RememberDrawn")));
}
