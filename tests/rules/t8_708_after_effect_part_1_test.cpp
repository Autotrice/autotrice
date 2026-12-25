/** @file t8_708_after_effect_part_1_test.cpp
 *  @brief After-effect readers: ChangeZone OptionalPrompt and the later-link amounts/conditions.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

namespace
{

QStringList reasonsOf(const QString &lines)
{
    const rules::CardScript script = rules::CardScript::parse(lines);
    QStringList all;
    const auto support = rules::checkSupport(script.faces.first());
    for (const auto &ability : support.abilities) {
        all += ability.reasons;
    }
    return all;
}

const char *kBackForSeconds =
    "Name:Back for Seconds\nManaCost:2 B\nTypes:Sorcery\nK:Bargain\n"
    "A:SP$ TargetOnly | Origin$ Graveyard | TgtZone$ Graveyard | TargetMin$ 0 | TargetMax$ 2 | TgtPrompt$ Choose | "
    "ValidTgts$ Creature.YouOwn | SubAbility$ DBCheat | SpellDescription$ x\n"
    "SVar:DBCheat:DB$ ChangeZone | ChooseFromDefined$ Targeted.cmcLE4 | OptionalPrompt$ Do you want to? | Optional$ "
    "True | Origin$ Graveyard | Destination$ Battlefield | Hidden$ True | Condition$ Bargain | ChangeNum$ 1 | "
    "SubAbility$ DBChangeAll\n"
    "SVar:DBChangeAll:DB$ ChangeZone | Defined$ Targeted | Origin$ Graveyard | Destination$ Hand\n";

} // namespace

TEST(T8708AfterEffect, BackForSecondsOptionalPromptIsAccepted)
{
    const QStringList reasons = reasonsOf(QString::fromLatin1(kBackForSeconds));
    EXPECT_TRUE(reasons.isEmpty()) << qPrintable(reasons.join(" ; "));
}

namespace
{

QString cacophony(const QString &secondGate, const QString &firstGate)
{
    return QStringLiteral(
               "Name:Mill Test\nManaCost:1 U\nTypes:Sorcery\nK:Kicker:3 U\n"
               "A:SP$ RepeatEach | RepeatPlayers$ Player.Opponent | RepeatSubAbility$ DBMill | SpellDescription$ x\n"
               "SVar:DBMill:DB$ Mill | Defined$ Player.IsRemembered | NumCards$ 8 | %1 | SubAbility$ DBMillKicked\n"
               "SVar:DBMillKicked:DB$ Mill | Defined$ Player.IsRemembered | NumCards$ Y | %2\n"
               "SVar:X:Count$TimesKicked\nSVar:Y:PlayerCountRemembered$CardsInLibrary/HalfUp\n")
        .arg(firstGate, secondGate);
}

} // namespace

TEST(T8708AfterEffect, MillGatedOnNotKickedDoesNotStaleTheKickedMillsLibraryCount)
{
    const QStringList reasons = reasonsOf(cacophony(
        QStringLiteral("Condition$ Kicked"), QStringLiteral("ConditionCheckSVar$ X | ConditionSVarCompare$ EQ0")));
    EXPECT_TRUE(reasons.isEmpty()) << qPrintable(reasons.join(" ; "));
}

TEST(T8708AfterEffect, AnUngatedEarlierMillStillStalesTheLibraryCount)
{
    const QStringList reasons =
        reasonsOf(cacophony(QStringLiteral("Condition$ Kicked"), QStringLiteral("StackDescription$ None")));
    EXPECT_TRUE(reasons.contains(QStringLiteral("repeat:Mill.NumCards.after-effect")))
        << qPrintable(reasons.join(" ; "));
}
