#include <gtest/gtest.h>
#include <libcockatrice/rules/replacement_spec.h>

using namespace rules;

namespace
{
const char *kExile = "DB$ ChangeZone | Hidden$ True | Origin$ All | Destination$ Exile | Defined$ ReplacedCard";

ReplacementSpec parseLine(const QString &line, const QString &svar = QString::fromLatin1(kExile))
{
    CardFace f;
    f.replacements.append(ScriptAbility::parse(line));
    f.svars.insert("Exile", svar);
    return ReplacementSpec::parse(f, f.replacements[0]);
}
} // namespace

TEST(ReplacementMovedExile, OtherCreatureIsAHolderExcludingRedirect)
{
    const ReplacementSpec s = parseLine(
        "Event$ Moved | ActiveZones$ Battlefield | Origin$ Battlefield | Destination$ Graveyard | ValidLKI$ Creature.Other | "
        "ReplaceWith$ Exile");
    EXPECT_EQ(s.kind, ReplacementSpec::GraveyardRedirect) << s.redirect.reasons.join(",").toStdString();
    EXPECT_TRUE(s.redirect.excludeHolder);
    EXPECT_FALSE(s.redirect.selfOnly);
    EXPECT_EQ(s.redirect.newDestination, "Exile");

    const ReplacementSpec withProps = parseLine(
        "Event$ Moved | ActiveZones$ Battlefield | Destination$ Graveyard | ValidCard$ Creature.Other+OppCtrl | ReplaceWith$ Exile");
    EXPECT_EQ(withProps.kind, ReplacementSpec::GraveyardRedirect);
    EXPECT_TRUE(withProps.redirect.excludeHolder);

    // Alternatives that mention Other, and lines without it, stay as before.
    const ReplacementSpec alts = parseLine(
        "Event$ Moved | ActiveZones$ Battlefield | Destination$ Graveyard | ValidCard$ Creature.Other,Land | ReplaceWith$ Exile");
    EXPECT_NE(alts.kind, ReplacementSpec::GraveyardRedirect);
    const ReplacementSpec plain = parseLine(
        "Event$ Moved | ActiveZones$ Battlefield | Destination$ Graveyard | ValidCard$ Creature | ReplaceWith$ Exile");
    EXPECT_EQ(plain.kind, ReplacementSpec::GraveyardRedirect);
    EXPECT_FALSE(plain.redirect.excludeHolder);
}

TEST(ReplacementMovedExile, StillManualForms)
{
    // Command-zone holders, a Cycling$ gate and entering-the-battlefield exiles are not graveyard redirects.
    EXPECT_NE(parseLine("Event$ Moved | ActiveZones$ Command | Destination$ Graveyard | ValidCard$ Card.Creature | ReplaceWith$ Exile").kind,
              ReplacementSpec::GraveyardRedirect);
    EXPECT_NE(parseLine("Event$ Moved | ValidCard$ Card.YouOwn+withCycling | Destination$ Graveyard | Cycling$ False | "
                        "ReplaceWith$ Exile | ActiveZones$ Battlefield")
                  .kind,
              ReplacementSpec::GraveyardRedirect);
    EXPECT_NE(parseLine("Event$ Moved | ActiveZones$ Battlefield | Destination$ Battlefield | ValidCard$ Creature.!token+!wasCast | "
                        "ReplaceWith$ Exile")
                  .kind,
              ReplacementSpec::GraveyardRedirect);
}
