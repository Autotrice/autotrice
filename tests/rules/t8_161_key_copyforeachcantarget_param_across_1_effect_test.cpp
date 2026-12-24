// CopySpellAbility CopyForEachCanTarget$ support judgement (effects/copy_spell.cpp). Made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/copy_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
bool supported(const char *ability)
{
    const QString text = QStringLiteral("Name:T\nManaCost:U\nTypes:Instant\nA:SP$ CopySpellAbility | ") +
                         QString::fromLatin1(ability) + QLatin1Char('\n');
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}
} // namespace

TEST(CopyForEachCanTarget, ParserReadsTheSelector)
{
    CopySpec spec;
    ASSERT_TRUE(CopySpec::parse(ScriptAbility::parse(QStringLiteral("DB$ CopySpellAbility | Defined$ "
                                                                    "TriggeredSpellAbility | CopyForEachCanTarget$ "
                                                                    "Creature.YouCtrl")),
                                {}, spec));
    EXPECT_TRUE(spec.isSupported()) << spec.unsupported.join(",").toStdString();
    EXPECT_EQ(spec.copyForEachCanTarget, "Creature.YouCtrl");
    EXPECT_TRUE(spec.canTargetSelector.isSupported());
}

TEST(CopyForEachCanTarget, TriggeredSpellWithPlainCardSelectorIsSupported)
{
    EXPECT_TRUE(supported("Defined$ TriggeredSpellAbility | Controller$ You | CopyForEachCanTarget$ Creature"));
    EXPECT_TRUE(supported("Defined$ TriggeredSpellAbility | Controller$ You | CopyForEachCanTarget$ Creature.YouCtrl"));
}

TEST(CopyForEachCanTarget, RecordDependentOrChosenFormsStayManual)
{
    EXPECT_FALSE(supported("Defined$ TriggeredSpellAbility | CopyForEachCanTarget$ Permanent.IsRemembered"));
    EXPECT_FALSE(supported("Defined$ TriggeredSpellAbility | CopyForEachCanTarget$ Creature.ControlledBy "
                           "TriggeredActivator"));
    // ChooseOnlyOne$ picks one copy (a different mechanism): still manual.
    EXPECT_FALSE(supported("Defined$ TriggeredSpellAbility | CopyForEachCanTarget$ Creature.YouCtrl | "
                           "ChooseOnlyOne$ True"));
    // A selector the reader doesn't know.
    EXPECT_FALSE(supported("Defined$ TriggeredSpellAbility | CopyForEachCanTarget$ Bogus$$"));
}
