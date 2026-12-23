// t8-191: X binding in trigger filters. A SpellCast `ValidCard$` that tests a stat against an SVar
// (`Card.cmcEQX`, `Card.cmcEQY`) is automated when the watcher's SVars hold a value the count parser reads;
// the spell's facts carry that value when the cast is judged. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_spellcast.h>

using namespace rules;

namespace
{

/// The support reasons of the one trigger on a face with the given SVars, each written `Name:value`.
QStringList reasonsFor(const QString &line, const QStringList &svars = {})
{
    CardFace face;
    face.triggers.append(ScriptAbility::parse(line));
    for (const QString &svar : svars) {
        const qsizetype colon = svar.indexOf(QLatin1Char(':'));
        face.svars.insert(svar.left(colon), svar.mid(colon + 1));
    }
    const FaceSupport support = checkSupport(face);
    return support.abilities.isEmpty() ? QStringList{QStringLiteral("none")} : support.abilities[0].reasons;
}

const QString kDoomTrigger = QStringLiteral("Mode$ SpellCast | ValidCard$ Card.cmcEQX | ValidActivatingPlayer$ You | "
                                            "TriggerZones$ Battlefield | Execute$ TrigGain");
const QStringList kGainChain{QStringLiteral("TrigGain:DB$ GainLife | Defined$ You | LifeAmount$ 1")};

SpellFacts spell(int cmc, std::optional<int> x = std::nullopt, QStringList types = {QStringLiteral("Instant")})
{
    SpellFacts facts;
    facts.card.typesKnown = true;
    facts.card.types = types;
    facts.card.cmcKnown = true;
    facts.card.cmc = cmc;
    facts.card.xValue = x;
    return facts;
}

} // namespace

// The SVar X is countable: the trigger is automated.
TEST(T8_191XBindingTriggerFilters, SpellCastValidCardXReadsTheWatchersSVar)
{
    const QStringList reasons =
        reasonsFor(kDoomTrigger, kGainChain + QStringList{QStringLiteral("X:Count$CardCounters.DOOM")});
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(',').toStdString();
}

TEST(T8_191XBindingTriggerFilters, MissingXStaysManual)
{
    const QStringList reasons = reasonsFor(kDoomTrigger, kGainChain);
    EXPECT_TRUE(reasons.contains(QStringLiteral("trigger-valid:Card.cmcEQX"))) << reasons.join(',').toStdString();
}

TEST(T8_191XBindingTriggerFilters, UnreadableXStaysManual)
{
    const QStringList reasons = reasonsFor(kDoomTrigger, kGainChain + QStringList{QStringLiteral("X:Count$Bogus")});
    EXPECT_TRUE(reasons.contains(QStringLiteral("trigger-valid:Card.cmcEQX"))) << reasons.join(',').toStdString();
}

// Y is bound like X (Chalice of the Void: `Card.cmcEQY` with `Y: Count$CardCounters.CHARGE`).
TEST(T8_191XBindingTriggerFilters, SpellCastValidCardYIsBoundToo)
{
    const QString line = QStringLiteral("Mode$ SpellCast | ValidCard$ Card.cmcEQY | ValidActivatingPlayer$ Player | "
                                        "TriggerZones$ Battlefield | Execute$ TrigGain");
    const QStringList reasons =
        reasonsFor(line, kGainChain + QStringList{QStringLiteral("Y:Count$CardCounters.CHARGE")});
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(',').toStdString();
}

// An Effect-hosted trigger has no watcher card, so its SVar cannot be counted: it stays manual even when the
// SVar is readable (Loki Laufeyson's delayed trigger).
TEST(T8_191XBindingTriggerFilters, EffectHostedTriggerStaysManual)
{
    CardFace face;
    face.svars.insert(QStringLiteral("X"), QStringLiteral("Count$CardPower"));
    face.svars.insert(QStringLiteral("TrigGain"), QStringLiteral("DB$ GainLife | Defined$ You | LifeAmount$ 1"));
    const ScriptAbility line = ScriptAbility::parse(
        QStringLiteral("Mode$ SpellCast | ValidCard$ Instant.cmcLEX,Sorcery.cmcLEX | Execute$ TrigGain"));
    EXPECT_TRUE(
        checkEffectTriggerLine(face, line).contains(QStringLiteral("trigger-valid:Instant.cmcLEX,Sorcery.cmcLEX")));
    // The same line on a printed watcher is automated: its card is there to count from.
    face.triggers.append(line);
    const FaceSupport support = checkSupport(face);
    ASSERT_FALSE(support.abilities.isEmpty());
    EXPECT_TRUE(support.abilities[0].reasons.isEmpty()) << support.abilities[0].reasons.join(',').toStdString();
}

// ValidSA$ spells do not bind X: that form keeps its old reason.
TEST(T8_191XBindingTriggerFilters, ValidSAXStaysManual)
{
    const QStringList reasons =
        reasonsFor(QStringLiteral("Mode$ SpellCast | ValidSA$ Spell.cmcEQX | Execute$ TrigGain"),
                   kGainChain + QStringList{QStringLiteral("X:Count$CardPower")});
    EXPECT_TRUE(reasons.contains(QStringLiteral("trigger-param:SpellCast.ValidSA"))) << reasons.join(',').toStdString();
}

// The filter keeps the SVar name; a stat test with no bound value answers Unknown, never a guess.
TEST(T8_191XBindingTriggerFilters, FilterKeepsTheSVarNameAndMatchesTheBoundValue)
{
    const SpellFilter filter = SpellFilter::parse(QStringLiteral("Card.cmcEQX"), true);
    ASSERT_TRUE(filter.isSupported()) << filter.unsupported.join(',').toStdString();
    EXPECT_TRUE(filter.usesX());
    EXPECT_EQ(filter.xVar(), QStringLiteral("X"));
    EXPECT_EQ(filter.matches(spell(3)), Match::Unknown);
    EXPECT_EQ(filter.matches(spell(3, 3)), Match::Yes);
    EXPECT_EQ(filter.matches(spell(3, 2)), Match::No);
}

// Every alternative keeps its own test: Mizzix reads Instant or Sorcery against the same X.
TEST(T8_191XBindingTriggerFilters, EachAlternativeKeepsItsX)
{
    const SpellFilter filter = SpellFilter::parse(QStringLiteral("Instant.cmcGTX,Sorcery.cmcGTX"), true);
    ASSERT_TRUE(filter.isSupported()) << filter.unsupported.join(',').toStdString();
    EXPECT_EQ(filter.xVar(), QStringLiteral("X"));
    EXPECT_EQ(filter.matches(spell(3, 2)), Match::Yes);
    EXPECT_EQ(filter.matches(spell(3, 4)), Match::No);
    EXPECT_EQ(filter.matches(spell(1, 4, {QStringLiteral("Creature")})), Match::No); // no alternative's type
}

// Pollywog Prodigy: a type property beside the X test still applies.
TEST(T8_191XBindingTriggerFilters, TypePropsBesideXStillApply)
{
    const SpellFilter filter = SpellFilter::parse(QStringLiteral("Card.nonCreature+cmcLTX"), true);
    ASSERT_TRUE(filter.isSupported()) << filter.unsupported.join(',').toStdString();
    EXPECT_EQ(filter.matches(spell(2, 3)), Match::Yes);
    EXPECT_EQ(filter.matches(spell(3, 3)), Match::No);
    EXPECT_EQ(filter.matches(spell(2, 3, {QStringLiteral("Creature")})), Match::No);
    EXPECT_EQ(filter.matches(spell(2)), Match::Unknown);
}

// Alternatives naming different SVars cannot share one bound value: the coverage reason stays.
TEST(T8_191XBindingTriggerFilters, TwoDifferentXVarsStayManual)
{
    CardFace face;
    face.svars.insert(QStringLiteral("X"), QStringLiteral("Count$CardPower"));
    face.svars.insert(QStringLiteral("Y"), QStringLiteral("Count$CardToughness"));
    const SpellFilter filter = SpellFilter::parse(QStringLiteral("Card.cmcEQX,Card.powerEQY"), true);
    EXPECT_TRUE(filter.usesX());
    EXPECT_TRUE(filter.xVar().isEmpty());
    EXPECT_FALSE(filter.unreadableX(face.svars).isEmpty());
}
