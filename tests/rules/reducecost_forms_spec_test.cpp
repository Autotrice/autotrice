// ReduceCost statics: pins the Valid$/Type$/Amount$ shapes cost_modifier already applies, and the shapes that stay
// manual. Lines are `S:` values as in Forge scripts; scripts are made-up (CR 601.2f).
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/cost_modifier.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasons(const char *line)
{
    CardFace face;
    return checkStaticLine(face, ScriptAbility::parse(QString::fromLatin1(line)));
}

CostModifier mod(const char *line)
{
    return CostModifier::parse(ScriptAbility::parse(QString::fromLatin1(line)));
}
} // namespace

TEST(ReducecostFormsSpecTest, FaceDownAndCastFromGraveyardFiltersAreSupported)
{
    const char *faceDown = "Mode$ ReduceCost | ValidCard$ Card.faceDown | Type$ Spell | Activator$ You | Amount$ 1";
    EXPECT_TRUE(reasons(faceDown).isEmpty());
    EXPECT_TRUE(mod(faceDown).isSupported());
    const char *fromGrave =
        "Mode$ ReduceCost | ValidCard$ Card.wasCastFromYourGraveyard | Type$ Spell | Activator$ You | Amount$ 2";
    EXPECT_TRUE(reasons(fromGrave).isEmpty());
    EXPECT_EQ(mod(fromGrave).amount, 2);
}

TEST(ReducecostFormsSpecTest, CommaListOfTypesIsSupported)
{
    const char *line = "Mode$ ReduceCost | ValidCard$ Instant,Sorcery | Type$ Spell | Activator$ You | Amount$ 1";
    EXPECT_TRUE(reasons(line).isEmpty());
    const CostModifier m = mod(line);
    EXPECT_EQ(m.applies, CostModifier::Applies::Spell);
    EXPECT_EQ(m.activator, CostModifier::Activator::You);
}

TEST(ReducecostFormsSpecTest, ConditionedAmountIsSupported)
{
    EXPECT_TRUE(
        reasons("Mode$ ReduceCost | ValidCard$ Card | Type$ Spell | Activator$ You | Amount$ 1 | CheckSVar$ X | "
                "SVarCompare$ GE1")
            .isEmpty());
}

TEST(ReducecostFormsSpecTest, FormsNeedingServerDataStayManual)
{
    // Chosen name, spell facts the server does not record, a player target, and a relative amount.
    EXPECT_EQ(reasons("Mode$ ReduceCost | ValidCard$ Card.NamedCard | Type$ Spell | Amount$ 1"),
              QStringList{"static:ReduceCost:valid:NamedCard"});
    EXPECT_EQ(reasons("Mode$ ReduceCost | ValidCard$ Card | ValidSpell$ Spell.Bargain | Activator$ You | Amount$ 1"),
              QStringList{"static:ReduceCost:validSpell:Spell.Bargain"});
    EXPECT_EQ(
        reasons("Mode$ ReduceCost | ValidCard$ Card | ValidSpell$ Spell.isCastFaceDown | Activator$ You | Amount$ 1"),
        QStringList{"static:ReduceCost:validSpell:Spell.isCastFaceDown"});
    EXPECT_EQ(reasons("Mode$ ReduceCost | ValidCard$ Card | ValidTarget$ Player | Activator$ You | Amount$ 1"),
              QStringList{"static:ReduceCost:validTarget:Player"});
    EXPECT_EQ(reasons("Mode$ ReduceCost | ValidCard$ Card | Type$ Spell | Activator$ You | Amount$ 1 | Relative$ True"),
              QStringList{"static:ReduceCost:cond:Relative"});
}
