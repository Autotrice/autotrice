// T5B-COPY-SOURCE: a copy names what it copies through the link that ran before it (`Defined$ Targeted`), and a
// parameterized keyword the keyword machinery grants is a readable copy exception. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/copy_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasons(const char *line, const TriggerScope &scope = {})
{
    return checkAbilityLink(ScriptAbility::parse(QString::fromLatin1(line)), false, nullptr, scope);
}
} // namespace

// A copy in a sub-ability chain names the earlier link's target; it has no `ValidTgts$` of its own.
TEST(CopySource, TargetedNamesTheEarlierLinksTarget)
{
    EXPECT_TRUE(reasons("DB$ CopySpellAbility | Defined$ Targeted | MayChooseTarget$ True").isEmpty());
    EXPECT_TRUE(
        reasons("DB$ CopySpellAbility | Defined$ Targeted | Controller$ You | MayChooseTarget$ True").isEmpty());
    // Kimahri's "you may have this become a copy of that creature".
    const QStringList kimahri =
        reasons("DB$ Clone | Defined$ Targeted | Optional$ True | NewName$ Test Name | AddKeywords$ Vigilance");
    EXPECT_TRUE(kimahri.isEmpty()) << kimahri.join(",").toStdString();
    // What the earlier link targeted is not the source itself.
    EXPECT_FALSE(reasons("DB$ CopySpellAbility | Defined$ Self").isEmpty());
}

// AddKeywords$ reads a keyword with a parameter that the keyword machinery can grant.
TEST(CopySource, AParameterizedKeywordTheKeywordMachineryGrantsIsRead)
{
    TriggerScope scope;
    scope.hasTriggeredCard = true;
    scope.hasTriggeredNewCard = true;
    scope.hasTriggeredCardFacts = true;
    const QStringList toxic = reasons("AB$ CopyPermanent | Defined$ TriggeredCardLKICopy | AddKeywords$ Toxic:1 | "
                                      "SetPower$ 1 | SetToughness$ 1",
                                      scope);
    EXPECT_TRUE(toxic.isEmpty()) << toxic.join(",").toStdString();
    // A parameter the keyword machinery cannot grant stays manual.
    EXPECT_FALSE(reasons("AB$ CopyPermanent | Defined$ TriggeredCardLKICopy | AddKeywords$ Ward:2", scope).isEmpty());
}

// A populate copies with no exceptions, so pumped keywords stay manual: the handler refuses them (#2290). Only Haste on
// a token that leaves at the next end step is applied, as a buff on the token (#2680).
TEST(CopySource, PopulateWithPumpedKeywordsStaysManual)
{
    EXPECT_TRUE(reasons("DB$ CopyPermanent | Populate$ True | PumpKeywords$ Haste | AtEOT$ Sacrifice").isEmpty());
    EXPECT_FALSE(reasons("DB$ CopyPermanent | Populate$ True | PumpKeywords$ Flying | AtEOT$ Sacrifice").isEmpty());
    EXPECT_FALSE(reasons("DB$ CopyPermanent | Populate$ True | PumpKeywords$ Haste").isEmpty());
}
