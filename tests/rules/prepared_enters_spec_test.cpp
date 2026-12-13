// PREPARED-2 (CR 614.12, 723.2): `K:ETBReplacement:Other:<SVar>` with a plain `AlterAttribute | Attributes$ Prepared`
// is understood by the support side; any other param leaves the line manual with
// `keyword:ETBReplacement.prepared.<param>`. Fixtures are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effects/alter_attribute.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{

CardScript fox(const QString &svar)
{
    return CardScript::parse(
        "Name:Test Fox\nManaCost:2 W\nTypes:Creature Fox\nPT:2/3\nK:ETBReplacement:Other:DBPrepare\n"
        "SVar:DBPrepare:" +
        svar +
        "\nAlternateMode:Prepare\nALTERNATE\n\nName:Test Hop\nManaCost:W\nTypes:Instant\n"
        "A:SP$ Draw | NumCards$ 1\n");
}

QStringList reasonsOfKeyword(const CardScript &script)
{
    const FaceSupport support = checkSupport(script.faces[0]);
    QStringList out;
    for (const KeywordSupport &k : support.keywordLines) {
        out += k.reasons;
    }
    return out;
}

TEST(PreparedEntersSpec, APlainSelfLineIsSupported)
{
    const CardScript script = fox("DB$ AlterAttribute | Attributes$ Prepared | SpellDescription$ It enters prepared.");
    const EtbPrepared parsed = EtbPrepared::parse(script.faces[0].keywords.value(0), script.faces[0].svars);
    EXPECT_TRUE(parsed.present);
    EXPECT_TRUE(parsed.isValid());
    const FaceSupport support = checkSupport(script.faces[0]);
    ASSERT_EQ(support.keywordLines.size(), 1);
    EXPECT_TRUE(support.keywordLines[0].recognised);
    EXPECT_TRUE(reasonsOfKeyword(script).isEmpty());
}

TEST(PreparedEntersSpec, ConditionsDefinedAndSubAbilitiesStayManualWithAReason)
{
    EXPECT_EQ(reasonsOfKeyword(fox("DB$ AlterAttribute | Attributes$ Prepared | ConditionPresent$ Creature.Other")),
              QStringList{"keyword:ETBReplacement.prepared.ConditionPresent"});
    EXPECT_EQ(reasonsOfKeyword(fox("DB$ AlterAttribute | Attributes$ Prepared | Defined$ Targeted")),
              QStringList{"keyword:ETBReplacement.prepared.Defined"});
    EXPECT_EQ(reasonsOfKeyword(fox("DB$ AlterAttribute | Attributes$ Prepared | SubAbility$ Other")),
              QStringList{"keyword:ETBReplacement.prepared.SubAbility"});
}

TEST(PreparedEntersSpec, OtherAttributesAndOtherReplacementsAreNotThisLine)
{
    const CardScript saddled = fox("DB$ AlterAttribute | Attributes$ Saddled");
    EXPECT_FALSE(EtbPrepared::parse(saddled.faces[0].keywords.value(0), saddled.faces[0].svars).present);
    EXPECT_FALSE(EtbPrepared::parse("etbCounter:P1P1:1", {}).present);
    EXPECT_FALSE(EtbPrepared::parse("ETBReplacement:Other:Missing", {}).present);
}

TEST(PreparedEntersSpec, TheCardStillReportsTheCastCopyReason)
{
    const CardScript script = fox("DB$ AlterAttribute | Attributes$ Prepared");
    const FaceSupport back = checkSupport(script.faces[1]);
    bool named = false;
    for (const AbilitySupport &a : back.abilities) {
        named = named || a.reasons.contains("prepared:cast-copy");
    }
    EXPECT_TRUE(named);
}

} // namespace
