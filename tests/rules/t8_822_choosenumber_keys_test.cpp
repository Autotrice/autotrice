// t8-822: a chain-ending ChooseNumber whose number is read by Count$ChosenNumber on the face (a static) rather than by
// a later link is kept on the source permanent. Scripts are made-up cards in Forge's script syntax.
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/choose_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList allReasons(const QString &text)
{
    const CardFace face = CardScript::parse(text).faces[0];
    const FaceSupport support = checkSupport(face);
    QStringList out;
    for (const auto &a : support.abilities) {
        out += a.reasons;
    }
    out += support.vetoReasons;
    return out;
}

const QMap<QString, QString> kReadByStatic = {{"X", "Count$ChosenNumber"}, {"Y", "Number$7/Minus.X"}};
} // namespace

TEST(T8_822ChooseNumber, UpkeepChoiceReadByACharacteristicStaticIsSupported)
{
    const QStringList reasons = allReasons(
        "Name:Test Shape\nManaCost:6\nTypes:Artifact Creature Shapeshifter\nPT:*/7-*\n"
        "K:ETBReplacement:Other:ChooseNumber\n"
        "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | OptionalDecider$ You | "
        "Execute$ ChooseNumber | TriggerDescription$ x\n"
        "SVar:ChooseNumber:DB$ ChooseNumber | Defined$ You | Min$ 0 | Max$ 7 | AILogic$ Min\n"
        "S:Mode$ Continuous | CharacteristicDefining$ True | SetPower$ X | SetToughness$ Y | Description$ x\n"
        "SVar:X:Count$ChosenNumber\nSVar:Y:Number$7/Minus.X\n");
    EXPECT_FALSE(reasons.contains("choosenumber:unused")) << reasons.join(",").toStdString();
}

TEST(T8_822ChooseNumber, KeptOnSourceNeedsAFaceReaderAndNoLaterLink)
{
    const ScriptAbility plain = ScriptAbility::parse("DB$ ChooseNumber | Defined$ You | Min$ 0 | Max$ 7");
    EXPECT_TRUE(ChooseNumberSpec::keptOnSource(plain, &kReadByStatic));
    const QMap<QString, QString> none;
    EXPECT_FALSE(ChooseNumberSpec::keptOnSource(plain, &none));
    EXPECT_FALSE(ChooseNumberSpec::keptOnSource(plain, nullptr));
    EXPECT_TRUE(checkAbilityLink(plain, false, &none).contains("choosenumber:unused"));
    EXPECT_FALSE(checkAbilityLink(plain, false, &kReadByStatic).contains("choosenumber:unused"));
}

TEST(T8_822ChooseNumber, RandomSecretOrRememberingChoicesAreNotKept)
{
    for (const char *line :
         {"DB$ ChooseNumber | Min$ 0 | Max$ 7 | Random$ True", "DB$ ChooseNumber | Min$ 0 | Max$ 7 | Secretly$ True",
          "DB$ ChooseNumber | Min$ 0 | Max$ 7 | RememberChosen$ True",
          "DB$ ChooseNumber | Min$ 0 | Max$ 7 | SubAbility$ DBX", "AB$ ChooseNumber | Cost$ T | Min$ 0 | Max$ 7",
          "DB$ ChooseNumber | Defined$ Opponent | Min$ 0 | Max$ 7"}) {
        EXPECT_FALSE(ChooseNumberSpec::keptOnSource(ScriptAbility::parse(line), &kReadByStatic)) << line;
    }
}

TEST(T8_822ChooseNumber, ALinkAnotherSVarChainsToIsNotKept)
{
    const QMap<QString, QString> chained = {{"X", "Count$ChosenNumber"},
                                            {"DBChoose", "DB$ ChooseNumber | Defined$ You | Min$ 0 | Max$ 7"},
                                            {"DBFirst", "DB$ Draw | NumCards$ 1 | SubAbility$ DBChoose"}};
    const ScriptAbility link = ScriptAbility::parse("DB$ ChooseNumber | Defined$ You | Min$ 0 | Max$ 7");
    EXPECT_FALSE(ChooseNumberSpec::keptOnSource(link, &chained));
    const QMap<QString, QString> alone = {{"X", "Count$ChosenNumber"},
                                          {"DBChoose", "DB$ ChooseNumber | Defined$ You | Min$ 0 | Max$ 7"}};
    EXPECT_TRUE(ChooseNumberSpec::keptOnSource(link, &alone));
}
