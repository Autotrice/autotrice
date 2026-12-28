/** @file repeat_each_pass_player_keys_test.cpp
 *  @brief #4410: the shared pass-player key table keeps the support check, the rewrite and instantiate() in step:
 *         every key support accepts as a pass-player read is rewritten per pass by instantiate().
 *  @ingroup Tests
 */

#include <QMap>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/repeat_each.h>

namespace
{

rules::RepeatEachPlan planFor(const QString &head, const QString &body)
{
    const QMap<QString, QString> svars{{"DBBody", body}};
    return rules::RepeatEachPlan::parse(rules::ScriptAbility::parse(head), svars);
}

} // namespace

TEST(RepeatEachPassPlayerKeys, EverySupportedPassPlayerKeyIsRewrittenByInstantiate)
{
    const QString head = QStringLiteral("DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBBody");
    ASSERT_FALSE(rules::passPlayerKeys().isEmpty());
    for (const QString &key : rules::passPlayerKeys()) {
        for (const QString &form : {"Remembered", "Player.IsRemembered", "RememberedPlayer", "RememberedController"}) {
            const auto plan = planFor(head, QStringLiteral("DB$ Pump | %1$ %2").arg(key, form));
            ASSERT_TRUE(plan.isSupported())
                << key.toStdString() << " = " << form.toStdString() << ": " << plan.reasons.join(",").toStdString();
            const auto chain = plan.instantiate(7, [](const QString &) { return 0; });
            ASSERT_EQ(chain.size(), 1) << key.toStdString();
            EXPECT_EQ(chain.first().param(key), "RepeatEachPlayer:7")
                << key.toStdString() << " = " << form.toStdString() << " must be rewritten by instantiate()";
        }
    }
}

TEST(RepeatEachPassPlayerKeys, EveryCardPassPlayerKeyIsRewrittenByInstantiateCard)
{
    const QString head = QStringLiteral("DB$ RepeatEach | RepeatCards$ Creature | RepeatSubAbility$ DBBody");
    ASSERT_FALSE(rules::passPlayerKeys().isEmpty());
    for (const QString &key : rules::passPlayerKeys()) {
        const auto plan = planFor(head, QStringLiteral("DB$ Pump | %1$ RememberedController").arg(key));
        ASSERT_TRUE(plan.isSupported()) << key.toStdString() << ": " << plan.reasons.join(",").toStdString();
        const auto chain = plan.instantiateCard(5);
        ASSERT_EQ(chain.size(), 1) << key.toStdString();
        EXPECT_EQ(chain.first().param(key), "RepeatEachPlayer:5")
            << key.toStdString() << " must be rewritten by instantiateCard()";
    }
}

TEST(RepeatEachPassPlayerKeys, RememberedSetAllowanceIsKeptAsWritten)
{
    const QString head =
        QStringLiteral("DB$ RepeatEach | RepeatPlayers$ Player.NotedForMoney | RepeatSubAbility$ DBNote "
                       "| ClearRememberedBeforeLoop$ True");
    const QMap<QString, QString> svars{
        {"DBNote", QStringLiteral("DB$ Bookkeeping | RememberObjects$ You | SubAbility$ DBBody")},
        {"DBBody", QStringLiteral("DB$ Token | TokenOwner$ Remembered | TokenScript$ c_a_treasure_sac")},
    };
    const auto token = rules::RepeatEachPlan::parse(rules::ScriptAbility::parse(head), svars);
    ASSERT_TRUE(token.isSupported()) << token.reasons.join(",").toStdString();
    EXPECT_EQ(token.instantiate(2, [](const QString &) { return 0; }).at(1).param("TokenOwner"), "Remembered")
        << "a pass that remembers its player and the caster reads the remembered set as written";

    QMap<QString, QString> drawSvars = svars;
    drawSvars.insert("DBBody", QStringLiteral("DB$ Draw | Defined$ Remembered"));
    const auto draw = rules::RepeatEachPlan::parse(rules::ScriptAbility::parse(head), drawSvars);
    ASSERT_TRUE(draw.isSupported()) << draw.reasons.join(",").toStdString();
    EXPECT_EQ(draw.instantiate(2, [](const QString &) { return 0; }).at(1).param("Defined"), "Remembered")
        << "a pass that remembers its player and the caster reads the remembered set as written";
}
