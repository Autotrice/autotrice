// t8-501: a mana ability that targets is not a mana ability (CR 605.1a): it is offered as an
// activated ability on the stack, where its target is chosen. The X-bearing activation costs
// (several sacrifices, counters from among artifacts) are still named as manual.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/mana_ability.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const QString &text)
{
    const CardFace face = CardScript::parse(text).faces[0];
    const FaceSupport support = checkSupport(face);
    QStringList out;
    for (const AbilitySupport &ability : support.abilities) {
        out += ability.reasons;
    }
    return out;
}

int manaAbilityCount(const QString &text)
{
    return int(manaAbilities(CardScript::parse(text).faces[0]).size());
}

QString script(const char *line, const char *extra = "")
{
    return QStringLiteral("Name:Test\nManaCost:2\nTypes:Artifact\nA:AB$ ") + QString::fromLatin1(line) +
           QLatin1Char('\n') + QString::fromLatin1(extra);
}
} // namespace

TEST(T8_501ManaAbilitiesThatTarget, PlainManaAbilityStaysAManaAbility)
{
    const QString text = script("Mana | Cost$ T | Produced$ C");
    EXPECT_EQ(manaAbilityCount(text), 1);
    EXPECT_TRUE(reasonsOf(text).isEmpty());
}

TEST(T8_501ManaAbilitiesThatTarget, TargetedManaAbilityIsNotAManaAbility)
{
    // CR 605.1a: the target makes it a stack ability. Its plain {T} cost is still payable there, so it is supported.
    const QString text = script("Mana | Cost$ T | ValidTgts$ Player | Produced$ C");
    EXPECT_EQ(manaAbilityCount(text), 0);
    EXPECT_TRUE(reasonsOf(text).isEmpty()) << reasonsOf(text).join(QStringLiteral(", ")).toStdString();
}

TEST(T8_501ManaAbilitiesThatTarget, TargetedWithDefinedTargetedIsNotAManaAbility)
{
    // The same shape as the existing targeted-mana cards: Defined$ Targeted feeds who gets the mana.
    const QString text = script("Mana | Cost$ T | Defined$ Targeted | ValidTgts$ Player | Produced$ G");
    EXPECT_EQ(manaAbilityCount(text), 0);
    EXPECT_TRUE(reasonsOf(text).isEmpty()) << reasonsOf(text).join(QStringLiteral(", ")).toStdString();
}

TEST(T8_501ManaAbilitiesThatTarget, SeveralSacrificesForXIsStillNamed)
{
    // TARGETED-MANA-COST: Sac<X> is a multi-pick the activation payment does not read yet, so the card stays
    // manual under the reason it had before the routing (not renamed, not hidden).
    const QString text = script("Mana | Cost$ T Sac<X/Artifact> | XMin$ 1 | Chooser$ You | ValidTgts$ Player | "
                                "Produced$ Any | Amount$ Y",
                                "SVar:X:Count$xPaid\nSVar:Y:SVar$X/Times.3\n");
    EXPECT_EQ(manaAbilityCount(text), 0);
    EXPECT_EQ(reasonsOf(text), QStringList{QStringLiteral("mana-cost:Sac<X/Artifact>")});
}

TEST(T8_501ManaAbilitiesThatTarget, CountersRemovedFromAmongArtifactsForXIsStillNamed)
{
    // TARGETED-MANA-COST: RemoveAnyCounter<X1+> is a counter pick the activation payment does not read yet.
    const QString text =
        script("Mana | Cost$ RemoveAnyCounter<X1+/P1P1/Artifact> | XMin$ 1 | ValidTgts$ Player | Produced$ C | "
               "Amount$ X | RestrictValid$ CantCastNonArtifactSpells | SubAbility$ DBConvert",
               "SVar:X:Count$xPaid\n"
               "SVar:DBConvert:DB$ SetState | Mode$ Transform\n");
    EXPECT_EQ(manaAbilityCount(text), 0);
    EXPECT_EQ(reasonsOf(text), QStringList{QStringLiteral("mana-cost:RemoveAnyCounter<X1+/P1P1/Artifact>")});
}

TEST(T8_501ManaAbilitiesThatTarget, NonTargetedCostPartsStayManual)
{
    // The routing is for targeting lines only: a cost the mana path does not pay is still named on a plain line.
    const QString text = script("Mana | Cost$ T Sac<X/Artifact> | Produced$ C");
    EXPECT_EQ(manaAbilityCount(text), 1);
    EXPECT_EQ(reasonsOf(text), QStringList{QStringLiteral("mana-cost:Sac<X/Artifact>")});
}
