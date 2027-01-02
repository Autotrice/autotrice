/** @file t8_041_replacement_bodies_smaller_keys_part_1_of_test.cpp
 *  @brief T8-041 (part 1 of 3): REPLACEMENT-BODIES-SMALLER-KEYS. A replacement line is read by shape, not by SVar name:
 *         a counter-amount body is accepted whatever the line's description, and a BeginTurn line that skips an
 *         extra turn is a mechanism of its own instead of an unreadable body. Made-up cards only (Forge's syntax).
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/replacement_spec.h>

using namespace rules;

namespace
{
ReplacementSpec parseLine(const QString &line, const QString &svars = {})
{
    const QString text =
        QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Bear\nPT:1/1\nR:") + line + QLatin1Char('\n') + svars;
    const CardScript script = CardScript::parse(text);
    const CardFace &face = script.faces[0];
    return ReplacementSpec::parse(face, face.replacements.first());
}
} // namespace

TEST(T8_041ReplacementBodiesSmallerKeys, AddCounterAmountWithDescriptionIsRead)
{
    // Brad Boimler, Eager Ensign: Description$ is text, not a reason to refuse the counter-amount body.
    const ReplacementSpec spec =
        parseLine(QStringLiteral(
                      "Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ Permanent.YouCtrl+inZoneBattlefield | "
                      "ReplaceWith$ AddOneMoreCounters | Description$ x"),
                  QStringLiteral("SVar:AddOneMoreCounters:DB$ ReplaceCounter | ChooseCounter$ True | Amount$ X\n"
                                 "SVar:X:ReplaceCount$CounterNum/Plus.1"));
    EXPECT_EQ(spec.kind, ReplacementSpec::CounterAmountLine);
    EXPECT_EQ(spec.counterAmount().mode, ReplacementSpec::CounterAmount::PlusOne);
}

TEST(T8_041ReplacementBodiesSmallerKeys, AddCounterAmountKeepsItsCounterType)
{
    // Prairie Dog: ValidCounterType$ P1P1 narrows the amount change to that kind.
    const ReplacementSpec spec = parseLine(
        QStringLiteral("Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ Creature.YouCtrl+inZoneBattlefield | "
                       "ValidCounterType$ P1P1 | ReplaceWith$ AddOneMoreCounters | Description$ x"),
        QStringLiteral("SVar:AddOneMoreCounters:DB$ ReplaceCounter | ValidCounterType$ P1P1 | ChooseCounter$ True | "
                       "Amount$ Y\nSVar:Y:ReplaceCount$CounterNum/Plus.1"));
    EXPECT_EQ(spec.kind, ReplacementSpec::CounterAmountLine);
    EXPECT_EQ(spec.filters().counterType, QStringLiteral("P1P1"));
}

TEST(T8_041ReplacementBodiesSmallerKeys, BeginTurnExtraTurnSkipIsRead)
{
    // Gerrard's Hourglass Pendant, Ugin's Nexus: every player's extra turn is skipped.
    const ReplacementSpec spec = parseLine(
        QStringLiteral("Event$ BeginTurn | ActiveZones$ Battlefield | ExtraTurn$ True | Skip$ True | Description$ x"));
    EXPECT_EQ(spec.kind, ReplacementSpec::ExtraTurnSkipLine);
    EXPECT_TRUE(spec.extraTurnSkip().present);
    EXPECT_EQ(spec.extraTurnSkip().who, ReplacementSpec::ExtraTurnSkip::Who::EveryPlayer);
    EXPECT_TRUE(spec.extraTurnSkip().appliesTo(1, 2));
}

TEST(T8_041ReplacementBodiesSmallerKeys, BeginTurnExtraTurnSkipOnlyOpponents)
{
    // Trouble in Pairs, Stranglehold: only an opponent's extra turn is skipped.
    const ReplacementSpec spec = parseLine(
        QStringLiteral("Event$ BeginTurn | ActiveZones$ Battlefield | ValidPlayer$ Opponent | ExtraTurn$ True | "
                       "Skip$ True"));
    EXPECT_EQ(spec.kind, ReplacementSpec::ExtraTurnSkipLine);
    EXPECT_TRUE(spec.extraTurnSkip().appliesTo(2, 1));
    EXPECT_FALSE(spec.extraTurnSkip().appliesTo(1, 1));
}

TEST(T8_041ReplacementBodiesSmallerKeys, BeginTurnSkipWithABodyStaysManual)
{
    // Time Vault: "you may skip that turn instead; if you do, untap this artifact" has a may and a body.
    const ReplacementSpec spec = parseLine(
        QStringLiteral("Event$ BeginTurn | ActiveZones$ Battlefield | ValidPlayer$ You | IsPresent$ Card.Self+tapped | "
                       "Optional$ True | ReplaceWith$ DBUntap"),
        QStringLiteral("SVar:DBUntap:DB$ Untap | Defined$ Self"));
    EXPECT_EQ(spec.kind, ReplacementSpec::Unsupported);
}
