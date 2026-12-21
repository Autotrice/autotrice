// t6u-spell-mana-turn-a: the parameters this slice reads for Mana / Play / CopySpellAbility / ChangeTargets /
// AddTurn.
// - ShowMessage$ is Forge's own log-line toggle: the server writes its own messages, so it changes no rule.
// - CopySpellAbility reads NonLegendary$ True (the copy of a legendary permanent spell isn't legendary).
// - ChangeTargets reads ChangeSingleTarget$, RandomTarget$, RandomTargetRestriction$ and Chooser$ You.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/change_targets.h>
#include <libcockatrice/rules/copy_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
ScriptAbility line(const char *text)
{
    return ScriptAbility::parse(QString::fromLatin1(text));
}

QStringList reasons(const char *text)
{
    return checkAbilityLink(line(text));
}

ChangeTargetsSpec specOf(const char *text)
{
    ChangeTargetsSpec spec;
    EXPECT_TRUE(ChangeTargetsSpec::parse(line(text), spec)) << text;
    return spec;
}
} // namespace

TEST(T6uSpellManaTurnATest, ShowMessageIsTextOnly)
{
    // ShowMessage$ toggles Forge's own log line for the effect. The server speaks its own messages, so either value
    // changes no rule and neither blocks the link.
    EXPECT_TRUE(reasons("SP$ AddTurn | NumTurns$ 1 | ShowMessage$ True").isEmpty())
        << reasons("SP$ AddTurn | NumTurns$ 1 | ShowMessage$ True").join(",").toStdString();
    EXPECT_TRUE(reasons("SP$ AddTurn | Defined$ You | NumTurns$ 1 | ShowMessage$ False").isEmpty());
}

TEST(T6uSpellManaTurnATest, CopySpellAbilityReadsNonLegendary)
{
    QMap<QString, QString> svars;
    CopySpec spec;
    ASSERT_TRUE(CopySpec::parse(line("SP$ CopySpellAbility | ValidTgts$ Card | TargetType$ Spell | NonLegendary$ True"),
                                svars, spec));
    EXPECT_TRUE(spec.unsupported.isEmpty()) << spec.unsupported.join(",").toStdString();
    EXPECT_TRUE(spec.nonLegendary);
    // The link itself passes the shared support check.
    EXPECT_TRUE(reasons("SP$ CopySpellAbility | ValidTgts$ Card | TargetType$ Spell | NonLegendary$ True").isEmpty())
        << reasons("SP$ CopySpellAbility | ValidTgts$ Card | TargetType$ Spell | NonLegendary$ True")
               .join(",")
               .toStdString();
    // Only a True/False flag is read; anything else is still refused.
    ASSERT_TRUE(CopySpec::parse(
        line("SP$ CopySpellAbility | ValidTgts$ Card | TargetType$ Spell | NonLegendary$ Maybe"), svars, spec));
    EXPECT_FALSE(spec.unsupported.isEmpty());
}

TEST(T6uSpellManaTurnATest, ChangeTargetsReadsSingleTargetAndRandomPick)
{
    const ChangeTargetsSpec single =
        specOf("SP$ ChangeTargets | TargetType$ Spell | ValidTgts$ Card | ChangeSingleTarget$ True");
    EXPECT_TRUE(single.isSupported()) << single.unsupported.join(",").toStdString();
    EXPECT_TRUE(single.changeSingleTarget);

    const ChangeTargetsSpec random = specOf("DB$ ChangeTargets | Defined$ TriggeredSpellAbility | RandomTarget$ True");
    EXPECT_TRUE(random.isSupported()) << random.unsupported.join(",").toStdString();
    EXPECT_TRUE(random.randomTarget);
    EXPECT_FALSE(random.hasRandomRestriction());

    const ChangeTargetsSpec restricted = specOf("DB$ ChangeTargets | Defined$ TriggeredSpellAbility | RandomTarget$ "
                                                "True | RandomTargetRestriction$ Creature.YouCtrl");
    EXPECT_TRUE(restricted.isSupported()) << restricted.unsupported.join(",").toStdString();
    EXPECT_TRUE(restricted.hasRandomRestriction());
    EXPECT_TRUE(restricted.randomRestrictsCards);
    EXPECT_TRUE(restricted.randomRestrictPlayers.isEmpty());
}

TEST(T6uSpellManaTurnATest, ChangeTargetsRandomRestrictionNeedsRandomTarget)
{
    // The restriction only narrows a random pick, so on its own it is not read (the link stays manual).
    const ChangeTargetsSpec spec =
        specOf("DB$ ChangeTargets | Defined$ TriggeredSpellAbility | RandomTargetRestriction$ Creature");
    EXPECT_FALSE(spec.isSupported());
    EXPECT_TRUE(spec.unsupported.contains(QStringLiteral("param:ChangeTargets.RandomTargetRestriction")));
}

TEST(T6uSpellManaTurnATest, ChangeTargetsChooserIsOnlyYou)
{
    // The server always has the link's controller pick, which is exactly Chooser$ You.
    const ChangeTargetsSpec you = specOf("SP$ ChangeTargets | TargetType$ Spell | ValidTgts$ Card | Chooser$ You");
    EXPECT_TRUE(you.isSupported()) << you.unsupported.join(",").toStdString();
    EXPECT_EQ(you.chooser, QStringLiteral("You"));

    // Another chooser would have to prompt a different player, which this handler does not do.
    const ChangeTargetsSpec other =
        specOf("SP$ ChangeTargets | TargetType$ Spell | ValidTgts$ Card | Chooser$ Opponent");
    EXPECT_FALSE(other.isSupported());
    EXPECT_TRUE(other.unsupported.contains(QStringLiteral("param:ChangeTargets.Chooser")));
}

TEST(T6uSpellManaTurnATest, ChangeTargetsBadFlagsStayRefused)
{
    for (const char *text : {"SP$ ChangeTargets | TargetType$ Spell | ValidTgts$ Card | ChangeSingleTarget$ Maybe",
                             "SP$ ChangeTargets | TargetType$ Spell | ValidTgts$ Card | RandomTarget$ Maybe"}) {
        const ChangeTargetsSpec spec = specOf(text);
        EXPECT_FALSE(spec.isSupported()) << text;
    }
}
