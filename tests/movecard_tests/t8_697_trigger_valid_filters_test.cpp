/** @file t8_697_trigger_valid_filters_test.cpp
 *  @brief t8-697: trigger valid filters that compare stats against a chosen number. Scripts are made-up copies in
 *         Forge syntax.
 *  @ingroup Tests
 */

#include <QDebug>
#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/valid_selector.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{
QStringList reasonsOf(const char *body)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Pilot\nPT:2/2\n") +
                         QString::fromLatin1(body) + QLatin1Char('\n');
    const rules::FaceSupport s = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
    QStringList out = s.vetoReasons;
    for (const rules::AbilitySupport &a : s.abilities) {
        out += a.reasons;
    }
    return out;
}
} // namespace

// The chosen number is not kept on the permanent, so a stat test against it stays manual (never silently unoffered).
TEST(TriggerValidFilters, SpellStatsAgainstChosenNumberStayManual)
{
    const QStringList r = reasonsOf(
        "K:ETBReplacement:Other:ChooseNum\n"
        "T:Mode$ SpellCast | ValidCard$ Card.powerEQX,Card.toughnessEQX,Card.baseLoyaltyEQX | ValidActivatingPlayer$ "
        "You | TriggerZones$ Battlefield | Execute$ TrigAnim\n"
        "SVar:ChooseNum:DB$ ChooseNumber | Min$ 1\n"
        "SVar:TrigAnim:DB$ Animate | ValidTgts$ Artifact,Creature | Types$ Artifact,Creature | Power$ X | "
        "Toughness$ X\n"
        "SVar:X:Count$ChosenNumber");
    EXPECT_EQ(r.join(",").toStdString(), "trigger-valid:Card.powerEQX,Card.toughnessEQX,Card.baseLoyaltyEQX");
}

TEST(TriggerValidFilters, SpellStatsAgainstBoardCountStillTrigger)
{
    const QStringList r = reasonsOf(
        "T:Mode$ SpellCast | ValidCard$ Card.powerEQX,Card.baseLoyaltyEQX | ValidActivatingPlayer$ You | "
        "TriggerZones$ Battlefield | Execute$ TrigDraw\n"
        "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n"
        "SVar:X:Count$CardPower");
    EXPECT_EQ(r.join(",").toStdString(), "");
}

TEST(TriggerValidFilters, BaseLoyaltyStat)
{
    rules::CardFacts planeswalker;
    planeswalker.baseLoyaltyKnown = true;
    planeswalker.baseLoyalty = 4;
    const rules::ValidSelector eq4 = rules::ValidSelector::parse(QStringLiteral("Card.baseLoyaltyEQ4"));
    EXPECT_TRUE(eq4.isSupported());
    EXPECT_EQ(eq4.matches(planeswalker), rules::Match::Yes);
    planeswalker.baseLoyalty = 3;
    EXPECT_EQ(eq4.matches(planeswalker), rules::Match::No);
    planeswalker.baseLoyaltyKnown = false;
    EXPECT_EQ(eq4.matches(planeswalker), rules::Match::Unknown);
}
