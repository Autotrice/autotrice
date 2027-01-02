// T8-007-REPLACEMENT-BODIES-DAMAGEDONE (part 1 of 2): a DamageDone refusal is named by the body API the chain
// reader stops on (`DamageDone.body:<api>`) instead of the card's SVar, and the ImmediateTrigger link carries the
// replaced amount. Made-up cards only (Forge's syntax, no real card scripts).

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/replacement_spec.h>

using namespace rules;

namespace
{
ReplacementSpec parseLine(const QString &line, const QString &svars)
{
    const QString text =
        QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Bear\nPT:1/1\nR:") + line + QLatin1Char('\n') + svars;
    const CardScript script = CardScript::parse(text);
    const CardFace &face = script.faces[0];
    return ReplacementSpec::parse(face, face.replacements.first());
}

const QString kPlayerDamage = QStringLiteral("Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | "
                                             "ReplaceWith$ Body | PreventionEffect$ True");
} // namespace

TEST(T8_007ReplacementBodiesDamageDone, AChainThatStopsOnAnApiNamesThatApi)
{
    // A ReplaceEffect redirect with a tail the redirect reader does not take: the body API is the mechanism gap.
    const ReplacementSpec spec = parseLine(
        QStringLiteral("Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | ReplaceWith$ Body | "
                       "DamageTarget$ Remembered"),
        QStringLiteral("SVar:Body:DB$ ReplaceEffect | VarName$ Affected | VarValue$ Remembered | "
                       "VarType$ Card | SubAbility$ Next\n"
                       "SVar:Next:DB$ Draw | Defined$ You | NumCards$ 1"));
    EXPECT_EQ(spec.kind, ReplacementSpec::Unsupported);
    EXPECT_EQ(spec.reason(), QStringLiteral("replacement:DamageDone.body:ReplaceEffect"));
}

TEST(T8_007ReplacementBodiesDamageDone, TheFirstFailingApiIsTheOneNamed)
{
    // The first link is read; the second is not, so the second is what the label names.
    const ReplacementSpec spec =
        parseLine(kPlayerDamage,
                  QStringLiteral(
                      "SVar:Body:DB$ PutCounter | Defined$ Self | CounterType$ OIL | CounterNum$ 1 | SubAbility$ Next\n"
                      "SVar:Next:DB$ ReplaceEffect | VarName$ Affected | VarValue$ You | VarType$ Player"));
    EXPECT_EQ(spec.kind, ReplacementSpec::Unsupported);
    EXPECT_EQ(spec.reason(), QStringLiteral("replacement:DamageDone.body:ReplaceEffect"));
}

TEST(T8_007ReplacementBodiesDamageDone, AFailureInsideAnAllowedLinkKeepsTheSVarLabel)
{
    // PutCounter is a link the chain reader takes; the line is refused by its counter amount, not by the body API.
    const ReplacementSpec spec = parseLine(
        QStringLiteral("Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Card.Self | ReplaceWith$ Body"),
        QStringLiteral("SVar:Body:DB$ PutCounter | Defined$ Self | CounterType$ OIL | CounterNum$ UnknownAmount"));
    EXPECT_EQ(spec.kind, ReplacementSpec::Unsupported);
    EXPECT_EQ(spec.reason(), QStringLiteral("replacement:DamageDone.Body"));
}

TEST(T8_007ReplacementBodiesDamageDone, ImmediateTriggerCarriesTheReplacedAmount)
{
    const ReplacementSpec spec = parseLine(
        kPlayerDamage, QStringLiteral("SVar:Body:DB$ ImmediateTrigger | Execute$ Trig | RememberSVarAmount$ X\n"
                                      "SVar:Trig:DB$ DealDamage | Defined$ You | NumDmg$ 1\n"
                                      "SVar:X:ReplaceCount$DamageAmount"));
    EXPECT_EQ(spec.kind, ReplacementSpec::DamageBodyLine);
    EXPECT_TRUE(spec.isApplied());
    ASSERT_TRUE(spec.runChain() != nullptr);
    EXPECT_EQ(spec.runChain()->body.api, QStringLiteral("ImmediateTrigger"));
}

TEST(T8_007ReplacementBodiesDamageDone, ImmediateTriggerWithAnUnreadableAmountStaysManual)
{
    const ReplacementSpec spec = parseLine(
        kPlayerDamage, QStringLiteral("SVar:Body:DB$ ImmediateTrigger | Execute$ Trig | RememberSVarAmount$ Unknown\n"
                                      "SVar:Trig:DB$ DealDamage | Defined$ You | NumDmg$ 1"));
    EXPECT_EQ(spec.kind, ReplacementSpec::Unsupported);
    EXPECT_EQ(spec.reason(), QStringLiteral("replacement:DamageDone.Body"));
}
