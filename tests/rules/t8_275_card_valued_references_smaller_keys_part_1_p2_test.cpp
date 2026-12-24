// T8-275 (part 1, p2): a player the permanent chose as it entered is readable by its later abilities.
// An "as it enters, choose a player" line keeps the player on the permanent, so a trigger or ability of that
// permanent may name `Defined$ ChosenPlayer` without an earlier ChoosePlayer link in the same chain.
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

const char *kDoll = "Name:Test Doll\nManaCost:5\nTypes:Artifact Creature Construct\nPT:0/1\n"
                    "K:ETBReplacement:Other:ChooseP\n"
                    "SVar:ChooseP:DB$ ChoosePlayer | Defined$ You | Choices$ Player | AILogic$ Curse\n"
                    "T:Mode$ DamageDoneOnce | Execute$ TrigDamage | ValidTarget$ Card.Self | "
                    "TriggerZones$ Battlefield\n"
                    "SVar:TrigDamage:DB$ DealDamage | NumDmg$ X | Defined$ ChosenPlayer\n"
                    "SVar:X:TriggerCount$DamageAmount\n";

} // namespace

TEST(T8_275CardValuedReferencesPart1P2, TriggerReadsThePlayerChosenAsItEntered)
{
    const FaceSupport support = checkCard(kDoll);
    EXPECT_FALSE(reasonsOf(support).contains(QStringLiteral("ChosenPlayer"))) << qPrintable(reasonsOf(support));
}

TEST(T8_275CardValuedReferencesPart1P2, ActivatedAbilityReadsThePlayerChosenAsItEntered)
{
    const FaceSupport support = checkCard("Name:Test Vise\nManaCost:1\nTypes:Artifact\n"
                                          "K:ETBReplacement:Other:ChooseP\n"
                                          "SVar:ChooseP:DB$ ChoosePlayer | Defined$ You | Choices$ Player\n"
                                          "A:AB$ DealDamage | Cost$ T | NumDmg$ 1 | Defined$ ChosenPlayer\n");
    EXPECT_FALSE(reasonsOf(support).contains(QStringLiteral("ChosenPlayer"))) << qPrintable(reasonsOf(support));
}

TEST(T8_275CardValuedReferencesPart1P2, WithoutAnyChoiceTheChosenPlayerStaysManual)
{
    const FaceSupport support = checkCard("Name:Test Vise\nManaCost:1\nTypes:Artifact\n"
                                          "A:AB$ DealDamage | Cost$ T | NumDmg$ 1 | Defined$ ChosenPlayer\n");
    EXPECT_TRUE(reasonsOf(support).contains(QStringLiteral("ChosenPlayer"))) << qPrintable(reasonsOf(support));
}

TEST(T8_275CardValuedReferencesPart1P2, EnteringChoiceDoesNotStopAStaticTriggerLineRunning)
{
    const CardFace face =
        CardScript::parse(QStringLiteral("Name:Test Idol\nManaCost:1\nTypes:Artifact\n"
                                         "K:ETBReplacement:Other:ChooseP\n"
                                         "SVar:ChooseP:DB$ ChoosePlayer | Defined$ You | Choices$ Player\n"
                                         "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | Execute$ TrigDraw | "
                                         "TriggerZones$ Battlefield\n"
                                         "SVar:TrigDraw:DB$ Draw | Defined$ You | NumCards$ 1\n"))
            .faces[0];
    ASSERT_FALSE(face.triggers.isEmpty());
    const bool plain = staticTriggerRuns(face, face.triggers[0]);
    CardFace noChoice = face;
    noChoice.keywords.clear();
    EXPECT_EQ(plain, staticTriggerRuns(noChoice, noChoice.triggers[0]));
}
