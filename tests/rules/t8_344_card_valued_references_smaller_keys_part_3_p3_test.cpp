/** @file t8_344_card_valued_references_smaller_keys_part_3_p3_test.cpp
 *  @brief Player.CardsInHandAtBeginningOfTurn (and its negation) read through PlayerSpec, so the
 *         Draw / DealDamage `Defined$ You.[!]CardsInHandAtBeginningOfTurn` lines of Mindstorm Crown are supported.
 *  @ingroup Tests
 */

#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/player_spec.h>
#include <libcockatrice/rules/script_support.h>

namespace
{

QStringList reasonsOf(const QString &lines)
{
    const rules::CardScript script =
        rules::CardScript::parse(QStringLiteral("Name:Sample\nManaCost:3\nTypes:Artifact\n") + lines);
    QStringList all;
    for (const rules::AbilitySupport &a : rules::checkSupport(script.faces.first()).abilities) {
        all.append(a.reasons);
    }
    return all;
}

} // namespace

TEST(CardsInHandAtTurnStart, PlayerSpecReadsBothSpellings)
{
    using K = rules::PlayerSpec::Kind;
    const rules::PlayerSpec had = rules::PlayerSpec::parse(QStringLiteral("You.CardsInHandAtBeginningOfTurn"));
    EXPECT_EQ(had.kind, K::CardsInHandAtTurnStart);
    EXPECT_FALSE(had.negated);
    EXPECT_EQ(had.base, K::You);
    const rules::PlayerSpec none = rules::PlayerSpec::parse(QStringLiteral("You.!CardsInHandAtBeginningOfTurn"));
    EXPECT_EQ(none.kind, K::CardsInHandAtTurnStart);
    EXPECT_TRUE(none.negated);
}

TEST(CardsInHandAtTurnStart, MindstormCrownIsSupported)
{
    const QStringList reasons = reasonsOf(
        "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigDraw\n"
        "SVar:TrigDraw:DB$ Draw | Defined$ You.!CardsInHandAtBeginningOfTurn | NumCards$ 1 | SubAbility$ DBPain\n"
        "SVar:DBPain:DB$ DealDamage | NumDmg$ 1 | Defined$ You.CardsInHandAtBeginningOfTurn\n");
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(", ").toStdString();
}

TEST(CardsInHandAtTurnStart, UnknownHandPropertyStaysRefused)
{
    const QStringList reasons =
        reasonsOf("T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigDraw\n"
                  "SVar:TrigDraw:DB$ Draw | Defined$ You.CardsInHandAtEndOfTurn | NumCards$ 1\n");
    EXPECT_FALSE(reasons.isEmpty());
}
