// T8-276 (part 1, p3): card-valued Defined$ references of PutCounter, GainControl and Investigate.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{

FaceSupport checkCard(const char *text)
{
    return checkSupport(CardScript::parse(QString::fromLatin1(text)).faces[0]);
}

QString reasonsOf(const FaceSupport &support)
{
    QStringList all;
    for (const AbilitySupport &a : support.abilities) {
        all.append(a.reasons);
    }
    return all.join(QLatin1Char(','));
}

const char *kGluntch =
    "Name:Test Gluntch\nManaCost:3\nTypes:Creature Jellyfish\nPT:1/1\n"
    "T:Mode$ Phase | Phase$ End of Turn | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ A\n"
    "SVar:A:DB$ ChoosePlayer | Defined$ You | Choices$ Player | RememberChosen$ True | SubAbility$ B\n"
    "SVar:B:DB$ PutCounter | Defined$ ChosenPlayer | Choices$ Creature.ControlledBy ChosenPlayer | "
    "Chooser$ ChosenPlayer | Placer$ ChosenPlayer | CounterType$ P1P1 | CounterNum$ 2\n";

} // namespace

TEST(T8_276CardValuedReferencesPart1P3, InvestigateForTheControllerOfTheRememberedCards)
{
    const FaceSupport s =
        checkCard("Name:Test Stone\nManaCost:1 W\nTypes:Instant\n"
                  "A:SP$ ChangeZoneAll | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Exile | ChangeType$ "
                  "TargetedCard.Self | RememberLKI$ True | SubAbility$ I\n"
                  "SVar:I:DB$ Investigate | Num$ 1 | Defined$ RememberedController | SubAbility$ C\n"
                  "SVar:C:DB$ Cleanup | ClearRemembered$ True\n");
    EXPECT_FALSE(reasonsOf(s).contains(QStringLiteral("Investigate.RememberedController")))
        << "error: " << qPrintable(reasonsOf(s));
}

TEST(T8_276CardValuedReferencesPart1P3, InvestigateStillRefusesOtherPlayerWords)
{
    const FaceSupport s = checkCard("Name:Test Sleuth\nManaCost:1\nTypes:Instant\n"
                                    "A:SP$ Investigate | Defined$ Player.Other\n");
    EXPECT_TRUE(reasonsOf(s).contains(QStringLiteral("defined:Investigate.")));
}

TEST(T8_276CardValuedReferencesPart1P3, PutCounterOnAPermanentOfTheChosenPlayerPick)
{
    const FaceSupport s = checkCard(kGluntch);
    EXPECT_FALSE(reasonsOf(s).contains(QStringLiteral("ChosenPlayer"))) << "error: " << qPrintable(reasonsOf(s));
    EXPECT_FALSE(reasonsOf(s).contains(QStringLiteral("Choices-with-subject")))
        << "error: " << qPrintable(reasonsOf(s));
}

TEST(T8_276CardValuedReferencesPart1P3, ChosenPlayerPickNeedsAnEarlierChoice)
{
    const FaceSupport s =
        checkCard("Name:Test NoChoice\nManaCost:3\nTypes:Creature Jellyfish\nPT:1/1\n"
                  "T:Mode$ Phase | Phase$ End of Turn | ValidPlayer$ You | TriggerZones$ Battlefield | "
                  "Execute$ B\n"
                  "SVar:B:DB$ PutCounter | Defined$ ChosenPlayer | Choices$ Creature.YouCtrl | "
                  "CounterType$ P1P1 | CounterNum$ 2\n");
    EXPECT_FALSE(reasonsOf(s).isEmpty());
}

TEST(T8_276CardValuedReferencesPart1P3, ChosenPlayerWithoutAPickStaysRefused)
{
    const FaceSupport s =
        checkCard("Name:Test Plain\nManaCost:3\nTypes:Creature Jellyfish\nPT:1/1\n"
                  "T:Mode$ Phase | Phase$ End of Turn | ValidPlayer$ You | TriggerZones$ Battlefield | "
                  "Execute$ A\n"
                  "SVar:A:DB$ ChoosePlayer | Defined$ You | Choices$ Player | SubAbility$ B\n"
                  "SVar:B:DB$ PutCounter | Defined$ ChosenPlayer | CounterType$ P1P1 | CounterNum$ 2\n");
    EXPECT_TRUE(reasonsOf(s).contains(QStringLiteral("defined:PutCounter.ChosenPlayer")));
}

TEST(T8_276CardValuedReferencesPart1P3, ChosenAndYouDoesNotPickTheCounterPermanent)
{
    const FaceSupport s =
        checkCard("Name:Test Both\nManaCost:3\nTypes:Creature Jellyfish\nPT:1/1\n"
                  "T:Mode$ Phase | Phase$ End of Turn | ValidPlayer$ You | TriggerZones$ Battlefield | "
                  "Execute$ A\n"
                  "SVar:A:DB$ ChoosePlayer | Defined$ You | Choices$ Player | RememberChosen$ True | SubAbility$ B\n"
                  "SVar:B:DB$ PutCounter | Defined$ ChosenAndYou | Choices$ Creature.YouCtrl | "
                  "CounterType$ P1P1 | CounterNum$ 2\n");
    EXPECT_FALSE(reasonsOf(s).isEmpty());
}
