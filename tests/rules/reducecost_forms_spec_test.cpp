// ReduceCost statics: pins the Valid$/Type$/Amount$ shapes cost_modifier already applies, and the shapes that stay
// manual. Lines are `S:` values as in Forge scripts; scripts are made-up (CR 601.2f).
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/cost_modifier.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/effects/effect_static.h>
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

TEST(ReducecostFormsSpecTest, OnlyFirstSpellIsSupportedForSpellPrices)
{
    // "The first <kind> spell you cast each turn": the server counts the activator's earlier matching casts.
    const char *line =
        "Mode$ ReduceCost | ValidCard$ Artifact | Activator$ You | Type$ Spell | OnlyFirstSpell$ True | Amount$ 1";
    EXPECT_TRUE(reasons(line).isEmpty());
    EXPECT_TRUE(mod(line).isSupported());
    EXPECT_TRUE(mod(line).onlyFirstSpell);
    const char *raise =
        "Mode$ RaiseCost | ValidCard$ Card | Activator$ Opponent | Type$ Spell | OnlyFirstSpell$ True | Amount$ 1";
    EXPECT_TRUE(reasons(raise).isEmpty());
    EXPECT_TRUE(mod(raise).onlyFirstSpell);
    EXPECT_FALSE(mod("Mode$ ReduceCost | ValidCard$ Artifact | Type$ Spell | Amount$ 1").onlyFirstSpell);
}

TEST(ReducecostFormsSpecTest, OnlyFirstSpellStaysManualOffASpellPriceOrWithAnotherValue)
{
    EXPECT_EQ(
        reasons("Mode$ ReduceCost | ValidCard$ Artifact | Activator$ You | Type$ Ability | OnlyFirstSpell$ True | "
                "Amount$ 1"),
        QStringList{"static:ReduceCost:cond:OnlyFirstSpell"});
    EXPECT_EQ(reasons("Mode$ ReduceCost | ValidCard$ Artifact | Activator$ You | Type$ Spell | OnlyFirstSpell$ False | "
                      "Amount$ 1"),
              QStringList{"static:ReduceCost:cond:OnlyFirstSpell"});
}

TEST(ReducecostFormsSpecTest, StaticReasonsMatchWhatTheFaceCheckReports)
{
    for (const char *line :
         {"Mode$ ReduceCost | ValidCard$ Card | Type$ Spell | Activator$ You | Amount$ 1",
          "Mode$ ReduceCost | ValidCard$ Card | ValidSpell$ Spell.Buyback | Activator$ You | Amount$ 2",
          "Mode$ RaiseCost | ValidCard$ Card | Type$ Spell | Activator$ Player.Enchanted | Amount$ 1",
          "Mode$ ReduceCost | ValidCard$ Card.Self | Type$ Spell | Amount$ 1 | ValidTarget$ Spell.Blue"}) {
        QStringList expected;
        for (const QString &why : CostModifier::staticReasons(ScriptAbility::parse(QString::fromLatin1(line)))) {
            expected.append(QStringLiteral("static:") +
                            (QString::fromLatin1(line).contains("RaiseCost") ? "RaiseCost" : "ReduceCost") + ":" + why);
        }
        EXPECT_EQ(reasons(line), expected) << line;
    }
}

namespace
{
QStringList effectReasons(const QString &staticLine, const QMap<QString, QString> &extra = {})
{
    QMap<QString, QString> svars = extra;
    svars.insert("Cheap", staticLine);
    const EffectStaticSpec spec =
        EffectStaticSpec::parse(ScriptAbility::parse("SP$ Effect | StaticAbilities$ Cheap | Duration$ EOT"), svars);
    return spec.reasons;
}
} // namespace

TEST(ReducecostFormsSpecTest, EffectHostedCostStaticsAreSupportedLikePrintedOnes)
{
    // Was refused as `static:mode.ReduceCost` whatever the line said.
    EXPECT_TRUE(
        effectReasons("Mode$ ReduceCost | ValidCard$ Creature | Type$ Spell | Activator$ You | Amount$ 1").isEmpty());
    EXPECT_TRUE(
        effectReasons("Mode$ RaiseCost | ValidCard$ Card | Type$ Spell | Activator$ Opponent | Amount$ 2").isEmpty());
    EXPECT_TRUE(effectReasons("Mode$ ReduceCost | ValidCard$ Card | Type$ Spell | Activator$ You | Amount$ X",
                              {{"X", "Count$ValidGraveyard Creature.YouOwn"}})
                    .isEmpty());
    EXPECT_TRUE(effectReasons(
                    "Mode$ ReduceCost | ValidCard$ Card | Type$ Spell | Activator$ You | Color$ W U B R G | Amount$ 1")
                    .isEmpty());
}

TEST(ReducecostFormsSpecTest, EffectHostedCostStaticsKeepTheSameReasons)
{
    EXPECT_EQ(effectReasons(
                  "Mode$ ReduceCost | ValidCard$ Artifact | Type$ Ability | Activator$ You | OnlyFirstSpell$ True | "
                  "Amount$ 1"),
              QStringList{"static:ReduceCost:cond:OnlyFirstSpell"});
    EXPECT_EQ(effectReasons("Mode$ ReduceCost | ValidCard$ Card | ValidSpell$ Spell.Dash | Activator$ You | Amount$ 2"),
              QStringList{"static:ReduceCost:validSpell:Spell.Dash"});
    EXPECT_EQ(effectReasons("Mode$ ReduceCost | ValidCard$ Card | Type$ Spell | Activator$ You | Amount$ X",
                            {{"X", "Count$ValidLibrary Dragon.YouOwn"}}),
              QStringList{"static:ReduceCost:amount:X"});
}
