// W22-8: `IsImprinted` / `!IsImprinted` selector properties: the card is among the cards imprinted on the source.
// Facts are hand-built; the server fills them in imprint_effect_test.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;
using rules::ScriptAbility;

namespace
{
CardFacts creature(bool imprintedKnown, bool imprinted)
{
    CardFacts c;
    c.typesKnown = true;
    c.types = {"Creature"};
    c.imprintedKnown = imprintedKnown;
    c.isImprinted = imprinted;
    return c;
}

EffectStaticSpec parseLink(const char *text, const QMap<QString, QString> &svars)
{
    return EffectStaticSpec::parse(ScriptAbility::parse(text), svars);
}

/// CE5: made-up scripts shaped like an effect that remembers a land and imprints its own source.
const QMap<QString, QString> kSvars = {
    {"Land", "Mode$ Continuous | AffectedZone$ Battlefield | Affected$ Card.IsRemembered+!IsImprinted | AddPower$ 1"},
    {"Play", "Mode$ Continuous | MayPlay$ True | Affected$ Card.IsImprinted+IsRemembered | AffectedZone$ Exile | "
             "Secondary$ True"},
    {"Cast", "Mode$ SpellCast | ValidCard$ Card.IsImprinted+IsRemembered+wasCastFromExile | Execute$ Done | "
             "Static$ True"},
    {"Done", "DB$ ChangeZone | Origin$ Command | Destination$ Exile | Defined$ Self"},
    {"OnlyImp", "Mode$ Continuous | Affected$ Card.IsImprinted | AddPower$ 1"},
    {"OnlyRem", "Mode$ Continuous | Affected$ Card.IsRemembered | AddPower$ 1"}};
} // namespace

TEST(ImprintEffectSpecTest, IsImprintedIsASupportedProperty)
{
    EXPECT_TRUE(ValidSelector::parse("Creature.IsImprinted").isSupported());
    EXPECT_TRUE(ValidSelector::parse("Card.!IsImprinted").isSupported());
    EXPECT_FALSE(ValidSelector::parse("Card.IsImprintedBogus").isSupported());
}

TEST(ImprintEffectSpecTest, IsImprintedMatchesOnlyImprintedCards)
{
    const ValidSelector in = ValidSelector::parse("Creature.IsImprinted");
    EXPECT_EQ(in.matches(creature(true, true)), Match::Yes);
    EXPECT_EQ(in.matches(creature(true, false)), Match::No);
    const ValidSelector out = ValidSelector::parse("Creature.!IsImprinted");
    EXPECT_EQ(out.matches(creature(true, true)), Match::No);
    EXPECT_EQ(out.matches(creature(true, false)), Match::Yes);
}

TEST(ImprintEffectSpecTest, UnknownWithoutASourceStaysUnanswerable)
{
    EXPECT_EQ(ValidSelector::parse("Creature.IsImprinted").matches(creature(false, false)), Match::Unknown);
    EXPECT_EQ(ValidSelector::parse("Creature.!IsImprinted").matches(creature(false, false)), Match::Unknown);
}

TEST(ImprintEffectSpecTest, ImprintAndRememberTogetherAreSupported)
{
    const auto both =
        parseLink("DB$ Effect | ValidTgts$ Land | RememberObjects$ Targeted & Self | ImprintCards$ Self | "
                  "StaticAbilities$ Land,Play | Duration$ Permanent | ForgetOnMoved$ Exile",
                  kSvars);
    EXPECT_TRUE(both.supported()) << both.reasons.join(",").toStdString();
    EXPECT_EQ(both.imprintObjects, QString("Self"));
    EXPECT_EQ(both.rememberObjects, QString("Targeted"));
    EXPECT_TRUE(both.remembersSelfToo);
    EXPECT_EQ(both.forgetOnMoved, QString("Exile"));

    const auto parent = parseLink("DB$ Effect | RememberObjects$ ParentTarget | ImprintCards$ ThisTargetedCard | "
                                  "StaticAbilities$ OnlyImp,OnlyRem | ExileOnMoved$ Battlefield",
                                  kSvars);
    EXPECT_TRUE(parent.supported()) << parent.reasons.join(",").toStdString();
    EXPECT_EQ(parent.imprintObjects, QString("Targeted"));
    EXPECT_EQ(parent.rememberObjects, QString("Targeted"));
    EXPECT_TRUE(
        parseLink("DB$ Effect | RememberObjects$ Targeted | ImprintCards$ Self | StaticAbilities$ OnlyImp", kSvars)
            .supported());
}

TEST(ImprintEffectSpecTest, EachKindOfStaticStillNeedsItsOwnSet)
{
    // Reading a set the link doesn't keep stays manual.
    EXPECT_TRUE(parseLink("DB$ Effect | ImprintCards$ Self | StaticAbilities$ OnlyRem", kSvars)
                    .reasons.contains("static:remembered"));
    EXPECT_TRUE(parseLink("DB$ Effect | RememberObjects$ Self | StaticAbilities$ OnlyImp", kSvars)
                    .reasons.contains("static:imprinted"));
    // An imprint an earlier link made is read beside a remembered set (#3553): the link keeps two sets.
    const auto earlier =
        parseLink("DB$ Effect | RememberObjects$ Self | ImprintCards$ Imprinted | StaticAbilities$ OnlyImp", kSvars);
    EXPECT_TRUE(earlier.supported()) << earlier.reasons.join(",").toStdString();
    EXPECT_EQ(earlier.imprintObjects, QString("Imprinted"));
    EXPECT_EQ(earlier.rememberObjects, QString("Self"));
    // The card the source is attached to is read beside a remembered set; a form no reader knows stays manual.
    const auto enchanted =
        parseLink("DB$ Effect | RememberObjects$ Self | ImprintCards$ Enchanted | StaticAbilities$ OnlyRem", kSvars);
    EXPECT_TRUE(enchanted.supported()) << enchanted.reasons.join(",").toStdString();
    EXPECT_TRUE(
        parseLink("DB$ Effect | RememberObjects$ Self | ImprintCards$ NoSuchForm | StaticAbilities$ OnlyRem", kSvars)
            .reasons.contains("param:Effect.ImprintCards.NoSuchForm"));
}

TEST(ImprintEffectSpecTest, ATriggerMayReadBothSetsAtOnce)
{
    const auto spec = parseLink("DB$ Effect | RememberObjects$ Self | ImprintCards$ Self | StaticAbilities$ Play | "
                                "Triggers$ Cast | Duration$ Permanent | ForgetOnMoved$ Exile",
                                kSvars);
    EXPECT_FALSE(spec.reasons.contains("trigger:remembered")) << spec.reasons.join(",").toStdString();
    // A word the link keeps no set for is refused.
    EXPECT_TRUE(parseLink("DB$ Effect | ImprintCards$ Self | StaticAbilities$ OnlyImp | Triggers$ Cast", kSvars)
                    .reasons.contains("trigger:remembered"));
    EXPECT_TRUE(parseLink("DB$ Effect | RememberObjects$ Self | StaticAbilities$ OnlyRem | Triggers$ Cast", kSvars)
                    .reasons.contains("trigger:remembered"));
}

namespace
{
const QMap<QString, QString> kPrevent = {
    {"ToImp", "Event$ DamageDone | Prevent$ True | ValidTarget$ Card.IsImprinted"},
    {"FromRemToImp",
     "Event$ DamageDone | Prevent$ True | ValidTarget$ Card.IsImprinted | ValidSource$ Creature.IsRemembered"},
    {"Both", "Event$ DamageDone | Prevent$ True | ValidTarget$ Creature.IsImprinted+IsRemembered"},
    {"MixedAlt", "Event$ DamageDone | Prevent$ True | ValidTarget$ Card.IsImprinted,Card.IsRemembered"},
    {"Redirect", "Event$ DamageDone | ValidTarget$ Card.IsImprinted | ReplaceWith$ Go | DamageTarget$ Imprinted"},
    {"Other", "Event$ DamageDone | Prevent$ True | ValidTarget$ Card.IsImprinted | IsPresent$ Card.IsImprinted"}};
} // namespace

TEST(ImprintEffectSpecTest, PreventLineMayReadTheImprintedSet)
{
    const EffectReplacementLine to = effectReplacementLine(kPrevent.value("ToImp"));
    EXPECT_TRUE(to.targetImprinted);
    EXPECT_FALSE(to.targetRemembered);
    EXPECT_EQ(to.line.param("ValidTarget"), QString("Card"));
    EXPECT_TRUE(parseLink("DB$ Effect | ImprintCards$ Self | ReplacementEffects$ ToImp", kPrevent).reasons.isEmpty());
    // Both sets on one link, each line side reading its own.
    const auto mixed = parseLink("DB$ Effect | ValidTgts$ Creature | RememberObjects$ Targeted | ImprintCards$ Self | "
                                 "ReplacementEffects$ FromRemToImp",
                                 kPrevent);
    EXPECT_EQ(mixed.reasons, QStringList{}) << mixed.reasons.join(",").toStdString();
    const EffectReplacementLine from = effectReplacementLine(kPrevent.value("FromRemToImp"));
    EXPECT_TRUE(from.targetImprinted);
    EXPECT_TRUE(from.sourceRemembered);
    // A card in both sets: the property pair is read as both flags.
    const EffectReplacementLine both = effectReplacementLine(kPrevent.value("Both"));
    EXPECT_TRUE(both.targetImprinted);
    EXPECT_TRUE(both.targetRemembered);
}

TEST(ImprintEffectSpecTest, PreventLineReadingAnUnkeptOrOddImprintStaysManual)
{
    // The link keeps no imprinted set.
    EXPECT_TRUE(
        parseLink("DB$ Effect | ReplacementEffects$ ToImp", kPrevent).reasons.contains("replacement:imprinted"));
    // A redirect target and any other mention of `Imprinted` stay manual.
    EXPECT_TRUE(parseLink("DB$ Effect | ImprintCards$ Self | ReplacementEffects$ Redirect", kPrevent)
                    .reasons.contains("replacement:imprinted"));
    EXPECT_TRUE(parseLink("DB$ Effect | ImprintCards$ Self | ReplacementEffects$ Other", kPrevent)
                    .reasons.contains("replacement:imprinted"));
    // Alternatives that read different sets are not one flag.
    EXPECT_FALSE(
        parseLink("DB$ Effect | ImprintCards$ Self | RememberObjects$ Self | ReplacementEffects$ MixedAlt", kPrevent)
            .reasons.isEmpty());
}
