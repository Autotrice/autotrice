/** @file repeat_each_token_owner_test.cpp
 *  @brief REPEAT-TOKENOWNER: a Token inside a RepeatEach over players is owned by the iteration's player.
 *  @ingroup Tests
 */

#include <QMap>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/player_spec.h>
#include <libcockatrice/rules/repeat_each.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/token_effect.h>

namespace
{

rules::RepeatEachPlan planFor(const QString &owner)
{
    QMap<QString, QString> svars;
    svars.insert("DBT", "DB$ Token | TokenScript$ c_1_1_goblin | TokenOwner$ " + owner);
    return rules::RepeatEachPlan::parse(
        rules::ScriptAbility::parse("DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBT"), svars);
}

} // namespace

TEST(RepeatEachTokenOwner, TheIterationPlayerOwnsTheTokens)
{
    for (const QString owner : {"Player.IsRemembered", "Remembered"}) {
        const auto plan = planFor(owner);
        ASSERT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
        const auto chain = plan.instantiate(3, [](const QString &) { return -1; });
        EXPECT_EQ(chain.first().param("TokenOwner"), "RepeatEachPlayer:3");
    }
}

TEST(RepeatEachTokenOwner, OtherOwnersStayAsWritten)
{
    const auto plan = planFor("You");
    ASSERT_TRUE(plan.isSupported());
    EXPECT_EQ(plan.instantiate(3, [](const QString &) { return -1; }).first().param("TokenOwner"), "You");
}

namespace
{
using rules::PlayerSpec;
using rules::ScriptAbility;

QStringList check(const QString &line, bool playerChosen = false, bool hasTarget = false)
{
    return rules::checkAbilityLink(ScriptAbility::parse(line), playerChosen, nullptr, {}, hasTarget);
}
} // namespace

TEST(TokenOwnerForms, TargetedSpellingsParse)
{
    EXPECT_EQ(PlayerSpec::parse("ThisTargetedPlayer").kind, PlayerSpec::Kind::TargetedPlayer);
    EXPECT_EQ(PlayerSpec::parse("TargetedAndYou").kind, PlayerSpec::Kind::TargetedAndYou);
    EXPECT_EQ(PlayerSpec::parse(".Chosen,You").kind, PlayerSpec::Kind::ChosenAndYou);
}

TEST(TokenOwnerForms, OwnTargetServesTheOwner)
{
    for (const char *owner : {"ThisTargetedPlayer", "Targeted", "TargetedAndYou"}) {
        EXPECT_TRUE(check(QStringLiteral("DB$ Token | ValidTgts$ Player | TargetUnique$ True | TokenOwner$ %1 | "
                                         "TokenAmount$ 2 | TokenScript$ c_a_treasure_sac")
                              .arg(owner))
                        .isEmpty())
            << owner;
    }
}

TEST(TokenOwnerForms, TargetUniqueNeedsATargetAndTrue)
{
    EXPECT_FALSE(check("DB$ Token | TargetUnique$ True | TokenScript$ x").isEmpty());
    EXPECT_FALSE(
        check("DB$ Token | ValidTgts$ Player | TargetUnique$ False | TokenOwner$ Targeted | TokenScript$ x").isEmpty());
}

TEST(TokenOwnerForms, ParentTargetNeedsAnEarlierTarget)
{
    const QString link = "DB$ Token | TokenScript$ c_a_treasure_sac | TokenOwner$ ParentTarget";
    EXPECT_FALSE(check(link).isEmpty());
    EXPECT_TRUE(check(link, false, true).isEmpty());
    // TargetedAndYou reads the link's own target only.
    EXPECT_FALSE(check("DB$ Token | TokenScript$ x | TokenOwner$ TargetedAndYou", false, true).isEmpty());
}

TEST(TokenOwnerForms, ChosenAndYouNeedsAChosenPlayer)
{
    const QString link = "DB$ Token | TokenScript$ w_1_1_spirit_flying | TokenAmount$ 3 | TokenOwner$ .Chosen,You";
    EXPECT_FALSE(check(link).isEmpty());
    EXPECT_TRUE(check(link, true).isEmpty());
}

namespace
{
QStringList chainReasons(const QString &abilities)
{
    rules::CardScriptLibrary library;
    library.addScript("x", ("Name:Test Spell\nManaCost:R\nTypes:Instant\n" + abilities).toUtf8().constData());
    const auto lookup = library.find(QStringLiteral("Test Spell"));
    if (!lookup) {
        return {QStringLiteral("no script")};
    }
    const rules::FaceSupport support = rules::checkSupport(lookup.script->faces[lookup.face]);
    QStringList out = support.vetoReasons;
    for (const rules::AbilitySupport &a : support.abilities) {
        out += a.reasons;
    }
    return out;
}
} // namespace

TEST(TokenOwnerForms, ParentTargetChainWantsALoneTargetingParent)
{
    const QString token = "SVar:DBToken:DB$ Token | TokenScript$ c_a_treasure_sac | TokenOwner$ ParentTarget\n";
    EXPECT_TRUE(
        chainReasons("A:SP$ DealDamage | ValidTgts$ Player | NumDmg$ 2 | SubAbility$ DBToken\n" + token).isEmpty());
    EXPECT_FALSE(chainReasons("A:SP$ GainLife | LifeAmount$ 2 | SubAbility$ DBToken\n" + token).isEmpty());
}
