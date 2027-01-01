// T8-759: Phases with a mass AllValid$ selector that leaves out the source (`Other`) and the cards an earlier link
// remembered (`!IsRemembered`) - Disciple of Caelus Nin. WontPhaseInNormal$ on the swap form stays manual.

#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

using namespace rules;

namespace
{
QStringList reasons(const char *link)
{
    return checkAbilityLink(ScriptAbility::parse(QString::fromLatin1(link)));
}
} // namespace

TEST(T8_759PhasingForms, DiscipleOfCaelusNinScriptIsSupported)
{
    const QString text = QStringLiteral(
        "Name:Test Disciple\nManaCost:4 W\nTypes:Creature Human Wizard\nPT:3/4\n"
        "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigRepeatEach "
        "| TriggerDescription$ When CARDNAME enters, each player chooses up to five permanents.\n"
        "SVar:TrigRepeatEach:DB$ RepeatEach | RepeatPlayers$ Player | StartingWith$ You | RepeatSubAbility$ "
        "DBChoosePermanent | SubAbility$ DBPhaseOut\n"
        "SVar:DBChoosePermanent:DB$ ChooseCard | ChoiceTitle$ Choose up to five permanents you control | MinAmount$ 0 "
        "| Amount$ 5 | Defined$ Remembered | Choices$ Permanent.RememberedPlayerCtrl | RememberChosen$ True | "
        "AILogic$ NotSelf\n"
        "SVar:DBPhaseOut:DB$ Phases | AllValid$ Permanent.Other+!IsRemembered | SubAbility$ DBCleanup\n"
        "SVar:DBCleanup:DB$ Cleanup | ClearChosenCard$ True | ClearRemembered$ True\n");
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    for (const auto &ability : s.abilities) {
        EXPECT_TRUE(ability.supported) << ability.reasons.join(",").toStdString();
    }
    EXPECT_FALSE(s.vetoed);
}

TEST(T8_759PhasingForms, OtherAndNotRememberedSelectorsAreRead)
{
    EXPECT_EQ(reasons("DB$ Phases | AllValid$ Permanent.Other+!IsRemembered"), QStringList{});
    EXPECT_EQ(reasons("DB$ Phases | AllValid$ Creature.Other"), QStringList{});
}

TEST(T8_759PhasingForms, NearbyFormsStayManual)
{
    EXPECT_TRUE(reasons("DB$ Phases | AllValid$ Creature.Self").contains("param:Phases.AllValid"));
    EXPECT_TRUE(
        reasons("DB$ Phases | AllValid$ Creature.Other | PhaseInOrOut$ True").contains("param:Phases.AllValid"));
    // t8-691 v2: "phases out until ..." is run now; on the swap form it still isn't.
    EXPECT_FALSE(reasons("DB$ Phases | AllValid$ Creature | WontPhaseInNormal$ True")
                     .contains("param:Phases.WontPhaseInNormal"));
    EXPECT_TRUE(reasons("DB$ Phases | Defined$ Self | PhaseInOrOut$ True | WontPhaseInNormal$ True")
                    .contains("param:Phases.WontPhaseInNormal"));
}

TEST(T8_759PhasingForms, IsRememberedWithoutAnEarlierProducerStaysManual)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:2 U\nTypes:Sorcery\n"
                                        "A:SP$ Phases | AllValid$ Creature.IsRemembered\n");
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_FALSE(s.abilities[0].supported);
    EXPECT_TRUE(s.abilities[0].reasons.contains(QStringLiteral("param:Phases.AllValid")));
}
