// Made-up Forge-syntax cards (no card names are special-cased); the shapes are the ones the
// continuous-static lines of the slice use.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/keyword_grant.h>
#include <libcockatrice/rules/mana_ability.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
CardFace face(const char *text)
{
    return CardScript::parse(QString::fromUtf8(text)).faces.value(0);
}

/// The reasons of the card's first continuous static line, with each reader's own parse state for a readable
/// failure.
QStringList reasonsOf(const CardFace &f)
{
    QStringList reasons = checkStaticLine(f, f.statics.value(0));
    for (const QString &why : checkSupport(f).manualReasons) {
        if (!reasons.contains(why)) {
            reasons.append(why);
        }
    }
    if (reasons.isEmpty()) {
        return reasons;
    }
    QStringList detail = reasons;
    const TypeGrant type = TypeGrant::parse(f.statics.value(0), f.svars);
    if (!type.unsupported.isEmpty()) {
        detail << QStringLiteral("[type unsupported=") + type.unsupported.join(QLatin1Char(',')) + QStringLiteral("]");
    }
    const KeywordGrant keyword = KeywordGrant::parse(f.statics.value(0), f.svars, true);
    if (!keyword.unsupported.isEmpty()) {
        detail << QStringLiteral("[keyword unsupported=") + keyword.unsupported.join(QLatin1Char(',')) +
                      QStringLiteral("]");
    }
    return detail;
}
} // namespace

// A characteristic-defining line that changes its own card's types and sets its P/T: the type change is a
// layer-4 grant the server applies like any other, so the CDA marker on the P/T half is no reason to refuse it.
TEST(ContinuousStaticKeys315, CdaTypeChangeWithSetPt)
{
    const CardFace f = face("Name:Test Ascendant\n"
                            "ManaCost:2 W W\n"
                            "Types:Legendary Planeswalker Test\n"
                            "Loyalty:3\n"
                            "S:Mode$ Continuous | Affected$ Card.Self | IsPresent$ Card.Self+counters_GE7_LOYALTY | "
                            "AddKeyword$ Flying & Indestructible | AddType$ Creature & Dragon & God | SetPower$ 7 | "
                            "SetToughness$ 7 | RemoveCardTypes$ True | CharacteristicDefining$ True\n");
    const QStringList reasons = reasonsOf(f);
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(",").toStdString();
}

// Set P/T plus a creature-type removal: the selector's properties (a supertype and the enchanted player's
// control) do not read the creature's types, so the line is applied in layer order and all keys are read.
TEST(ContinuousStaticKeys315, SetPtWithCreatureTypeRemovalOnNonTypeSelector)
{
    const CardFace f = face("Name:Test Conformity\n"
                            "ManaCost:4 W\n"
                            "Types:Enchantment Aura Curse\n"
                            "K:Enchant:Player\n"
                            "S:Mode$ Continuous | Affected$ Creature.nonLegendary+EnchantedPlayerCtrl | SetPower$ 3 | "
                            "SetToughness$ 3 | AddType$ Creature | RemoveCreatureTypes$ True\n");
    const QStringList reasons = reasonsOf(f);
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(",").toStdString();
}

// RemoveAllAbilities beside the colour, type, keyword and P/T layers of the same line (all read by their own
// reader, applied in layer order).
TEST(ContinuousStaticKeys315, RemoveAllAbilitiesBesideOtherLayers)
{
    const CardFace f = face("Name:Test Freeze\n"
                            "ManaCost:2 U\n"
                            "Types:Enchantment Aura\n"
                            "K:Enchant:Creature\n"
                            "S:Mode$ Continuous | AffectedDefined$ Enchanted | SetPower$ 0 | SetToughness$ 4 | "
                            "AddType$ Wall | AddColor$ Blue | RemoveAllAbilities$ True | AddKeyword$ Defender\n");
    const QStringList reasons = reasonsOf(f);
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(",").toStdString();
}

// The boundary of the test above: a line that takes the Creature card type away while another layer of the
// same line re-matches a `Creature` selector after the change stays manual (the affected set would be judged
// again on the changed types).
TEST(ContinuousStaticKeys315, CreatureTypeRemovalOnCreatureSelectorStaysManual)
{
    const CardFace f = face("Name:Test Beast\n"
                            "ManaCost:2 U\n"
                            "Types:Enchantment Aura\n"
                            "K:Enchant:Creature\n"
                            "S:Mode$ Continuous | Affected$ Creature.Enchanted | RemoveCreatureTypes$ True | "
                            "SetPower$ 2 | SetToughness$ 2\n");
    const QStringList reasons = reasonsOf(f);
    EXPECT_TRUE(reasons.contains(QStringLiteral("static-param:Continuous.RemoveCreatureTypes")))
        << reasons.join(",").toStdString();
}

// A card-type and artifact-type removal beside an AddType$ of two types and a cost-bearing keyword: the affected set
// is the attached permanent, which no type change can un-match. The cost-bearing keyword itself is not run from the
// static grant, so it reports its manual family (GRANTED-KW-MANUAL) without refusing the type change on its account.
TEST(ContinuousStaticKeys315, RemoveCardAndArtifactTypesBesideTypeAndKeywordGrant)
{
    const CardFace f = face("Name:Test Reconfiguration\n"
                            "ManaCost:W\n"
                            "Types:Enchantment Aura\n"
                            "K:Flash\n"
                            "K:Enchant:Creature,Vehicle\n"
                            "S:Mode$ Continuous | AffectedDefined$ Enchanted | AddType$ Artifact & Vehicle | "
                            "AddKeyword$ Crew:5 | RemoveCardTypes$ True | RemoveArtifactTypes$ True\n");
    const QStringList reasons = reasonsOf(f);
    EXPECT_TRUE(reasons.contains(QStringLiteral("granted-kw-manual:Crew"))) << reasons.join(",").toStdString();
    EXPECT_FALSE(reasons.contains(QStringLiteral("static-param:Continuous.RemoveCardTypes")))
        << reasons.join(",").toStdString();
    EXPECT_FALSE(reasons.contains(QStringLiteral("static-param:Continuous.RemoveArtifactTypes")))
        << reasons.join(",").toStdString();
}
