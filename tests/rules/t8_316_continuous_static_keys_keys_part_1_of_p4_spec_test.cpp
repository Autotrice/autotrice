// Made-up Forge-syntax cards (no card names are special-cased); the shapes are the ones the
// continuous-static lines of the slice use.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/keyword_grant.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
CardFace face(const char *text)
{
    return CardScript::parse(QString::fromUtf8(text)).faces.value(0);
}

/// The reasons of the card's first continuous static line, with each reader's own parse state for a readable failure.
QStringList reasonsOf(const CardFace &f)
{
    const QStringList reasons = checkStaticLine(f, f.statics.value(0));
    if (reasons.isEmpty()) {
        return reasons;
    }
    QStringList detail = reasons;
    const KeywordGrant keyword = KeywordGrant::parse(f.statics.value(0), f.svars, true);
    if (!keyword.unsupported.isEmpty()) {
        detail << QStringLiteral("[keyword unsupported=") + keyword.unsupported.join(QLatin1Char(',')) +
                      QStringLiteral("]");
    }
    const KeywordRemoval removal = KeywordRemoval::parse(f.statics.value(0));
    if (!removal.unsupported.isEmpty()) {
        detail << QStringLiteral("[removal unsupported=") + removal.unsupported.join(QLatin1Char(',')) +
                      QStringLiteral("]");
    }
    return detail;
}
} // namespace

// Blood Sun: lands lose all abilities except mana abilities (RemoveNonManaAbilities$). The server's ability-facts
// reader keeps the intrinsic mana abilities and drops the rest. This spec test only shows the line parses clean;
// the effect (a land keeps its mana abilities and loses the others) is asserted on the server in
// tests/movecard_tests/fix_2579_mana_ability_facts_test.cpp, LostNonManaAbilitiesAreNotClaimed.
TEST(ContinuousStaticKeys316, RemoveNonManaAbilitiesOnLands)
{
    const CardFace f = face("Name:Test Sun\n"
                            "ManaCost:2 R\n"
                            "Types:Enchantment\n"
                            "S:Mode$ Continuous | Affected$ Land | RemoveNonManaAbilities$ True\n");
    const QStringList reasons = reasonsOf(f);
    // Only selectors read those facts. Activation, triggers, statics and keywords don't, so the line stays manual
    // (#3020).
    EXPECT_TRUE(reasons.contains(QStringLiteral("static-param:Continuous.RemoveNonManaAbilities")))
        << reasons.join(",").toStdString();
}

// Sky Tether: a line that grants a keyword and removes another at once. The keyword layer reads both halves
// (the grant grants Defender, the removal drops Flying). The spec test only shows the line parses clean; the effect
// (Defender granted, then Trample removed, both gone with the static) is asserted on the server in
// tests/movecard_tests/removekeyword_test.cpp, AddKeywordBesideRemoveKeywordBothApply.
TEST(ContinuousStaticKeys316, AddKeywordBesideRemoveKeyword)
{
    const CardFace f = face("Name:Test Tether\n"
                            "ManaCost:W\n"
                            "Types:Enchantment Aura\n"
                            "K:Enchant:Creature\n"
                            "S:Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | "
                            "AddKeyword$ Defender | RemoveKeyword$ Flying\n");
    const QStringList reasons = reasonsOf(f);
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(",").toStdString();
}

// The add half of a grant-and-remove line is still judged: a keyword no reader runs is reported, not dropped.
TEST(ContinuousStaticKeys316, UnsupportedAddKeywordBesideRemoveKeywordIsReported)
{
    const CardFace f = face("Name:Test Tether Two\n"
                            "ManaCost:W\n"
                            "Types:Enchantment Aura\n"
                            "K:Enchant:Creature\n"
                            "S:Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | "
                            "AddKeyword$ NobodyKnowsThis | RemoveKeyword$ Flying\n");
    EXPECT_FALSE(checkStaticLine(f, f.statics.value(0)).isEmpty());
}

// Blade of the Oni: base P/T beside a colour, type and keyword grant (AddColor$ beside SetPower$).
TEST(ContinuousStaticKeys316, SetPowerBesideAddColorTypeAndKeyword)
{
    const CardFace f = face("Name:Test Oni\n"
                            "ManaCost:1 B\n"
                            "Types:Artifact Creature Equipment Demon\n"
                            "PT:3/1\n"
                            "K:Menace\n"
                            "S:Mode$ Continuous | AffectedDefined$ Equipped | Affected$ Creature | SetPower$ 5 | "
                            "SetToughness$ 5 | AddKeyword$ Menace | AddType$ Demon | AddColor$ Black\n");
    const QStringList reasons = reasonsOf(f);
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(",").toStdString();
}

// Spark Rupture: a card-type removal beside SetPower$ AffectedX. The Affected$ selector tests the Planeswalker card
// type the removal takes away, so the affected set would be re-matched on the changed types: that stays manual
// (M409), not a key this slice owns. It is recorded here as the boundary of SetPower$ AffectedX beside a type removal.
TEST(ContinuousStaticKeys316, CardTypeRemovalOnTypeTestedSelectorStaysManual)
{
    const CardFace f = face("Name:Test Rupture\n"
                            "ManaCost:2 W\n"
                            "Types:Enchantment\n"
                            "S:Mode$ Continuous | Affected$ Planeswalker.counters_GE1_LOYALTY | AddType$ Creature | "
                            "RemoveCardTypes$ True | RemoveAllAbilities$ True | SetPower$ AffectedX | "
                            "SetToughness$ AffectedX\n"
                            "SVar:AffectedX:Count$CardCounters.LOYALTY\n");
    const QStringList reasons = reasonsOf(f);
    EXPECT_TRUE(reasons.contains(QStringLiteral("static-param:Continuous.RemoveCardTypes")))
        << reasons.join(",").toStdString();
}

// Titania's Song: the same shape on a non-creature-artifact selector that also tests a card type the removal takes.
TEST(ContinuousStaticKeys316, CardTypeRemovalOnArtifactSelectorStaysManual)
{
    const CardFace f = face("Name:Test Song\n"
                            "ManaCost:3 G\n"
                            "Types:Enchantment\n"
                            "S:Mode$ Continuous | Affected$ Artifact.nonCreature | SetPower$ AffectedX | "
                            "SetToughness$ AffectedX | AddType$ Artifact & Creature | RemoveCardTypes$ True | "
                            "RemoveAllAbilities$ True\n"
                            "SVar:AffectedX:Count$CardManaCost\n");
    const QStringList reasons = reasonsOf(f);
    EXPECT_TRUE(reasons.contains(QStringLiteral("static-param:Continuous.RemoveCardTypes")))
        << reasons.join(",").toStdString();
}

// Eye of Nidhogg: SetColor$ + a creature-type removal + base P/T + keywords + Goad$ on a line whose affected set
// is the single enchanted creature (pinned, so the type removal does not re-match the selector).
TEST(ContinuousStaticKeys316, SetColorRemoveCreatureTypesWithGoadAndKeywords)
{
    const CardFace f = face("Name:Test Nidhogg\n"
                            "ManaCost:2 B\n"
                            "Types:Legendary Enchantment Aura\n"
                            "K:Enchant:Creature\n"
                            "S:Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | SetColor$ Black | "
                            "AddType$ Dragon | RemoveCreatureTypes$ True | SetPower$ 4 | SetToughness$ 2 | "
                            "AddKeyword$ Flying & Deathtouch | Goad$ True\n");
    const QStringList reasons = reasonsOf(f);
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(",").toStdString();
}
