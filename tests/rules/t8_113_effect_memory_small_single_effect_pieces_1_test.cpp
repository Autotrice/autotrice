// t8-113: effect-memory single-effect pieces (1 of 2). This file covers the pieces that are read at parse time:
// a `Remembered` base narrowed by properties, and the `Imprinted.ExiledWithSource` reference (the imprinted cards
// still in exile). Scripts are made-up cards unless a real card is named.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{
QString joined(const QStringList &reasons)
{
    return reasons.isEmpty() ? QStringLiteral("<none>") : reasons.join(QStringLiteral(", "));
}

/// A sorcery carrying @p ability and @p extra (SVar lines).
QString spell(const QString &ability, const QString &extra = QString())
{
    return QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + ability + QLatin1Char('\n') + extra;
}

/// The reasons the abilities of @p text raise (empty when every line is supported).
QStringList abilityReasons(const QString &text)
{
    const FaceSupport support = checkSupport(CardScript::parse(text).faces[0]);
    QStringList out;
    for (const AbilitySupport &ability : support.abilities) {
        if (!ability.supported) {
            out.append(ability.source + QLatin1Char('=') + joined(ability.reasons));
        }
    }
    return out;
}

/// A 1/1 creature carrying @p lines.
QString creature(const QString &lines)
{
    return QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Human\nPT:1/1\n") + lines;
}
} // namespace

// A `Remembered` base with properties is the remembered set narrowed by them, as ChangeType$ and ValidCards$ write it.
TEST(T813EffectMemory, RememberedBaseWithPropertiesIsSupported)
{
    EXPECT_EQ(abilityReasons(spell(QStringLiteral("ChangeZoneAll | ChangeType$ Remembered.Aura+White+Attached+YouOwn "
                                                   "| Origin$ Battlefield | Destination$ Hand"))),
              QStringList{})
        << "ChangeType$ Remembered.Aura+White+Attached+YouOwn";
    EXPECT_EQ(abilityReasons(spell(QStringLiteral("DestroyAll | ValidCards$ Remembered.Equipment+Attached"))),
              QStringList{})
        << "ValidCards$ Remembered.Equipment+Attached";
    // The bare base still reads the whole remembered set.
    EXPECT_EQ(abilityReasons(spell(QStringLiteral("ChangeZone | Origin$ Battlefield | Destination$ Hand | Defined$ "
                                                   "Remembered"))),
              QStringList{});
}

// A property the selector does not know is still refused under the Remembered base: only the base is new.
TEST(T813EffectMemory, RememberedBaseStillRefusesUnknownProperties)
{
    EXPECT_FALSE(abilityReasons(spell(QStringLiteral("DestroyAll | ValidCards$ Remembered.NotAProperty"))).isEmpty());
}

// The base matches the remembered cards and the properties narrow them; with no memory it stays Unknown (never
// "every card").
TEST(T813EffectMemory, RememberedBaseMatchesOnlyRememberedCards)
{
    const ValidSelector selector = ValidSelector::parse(QStringLiteral("Remembered.Aura"));
    ASSERT_TRUE(selector.isSupported()) << joined(selector.unsupported).toStdString();
    CardFacts card;
    card.rememberedKnown = true;
    card.isRemembered = true;
    card.typesKnown = true;
    card.types = {QStringLiteral("Aura")};
    EXPECT_EQ(selector.matches(card), Match::Yes);
    card.types = {QStringLiteral("Creature")};
    EXPECT_EQ(selector.matches(card), Match::No);
    card.isRemembered = false;
    EXPECT_EQ(selector.matches(card), Match::No);
    // No memory: the base is Unknown, and a definite property answer still decides (No stays No).
    card.rememberedKnown = false;
    EXPECT_EQ(selector.matches(card), Match::No);
    card.typesKnown = false;
    EXPECT_EQ(selector.matches(card), Match::Unknown);
}

// Mimic Vat / Myr Welder: Imprinted.ExiledWithSource names the imprinted cards, so it reads as the Imprinted record.
TEST(T813EffectMemory, ImprintedExiledWithSourceIsTheImprintedRecord)
{
    EXPECT_EQ(DefinedSpec::parse(QStringLiteral("Imprinted.ExiledWithSource")).kind, DefinedSpec::Imprinted);
    EXPECT_EQ(DefinedSpec::parse(QStringLiteral("Imprinted")).kind, DefinedSpec::Imprinted);
    // A suffix that names no known record stays refused.
    EXPECT_EQ(DefinedSpec::parse(QStringLiteral("Imprinted.Nonsense")).kind, DefinedSpec::Unsupported);
    // The card-state properties read the same imprint record in a selector.
    const ValidSelector sel = ValidSelector::parse(QStringLiteral("Card.IsImprinted+ExiledWithSource"));
    EXPECT_TRUE(sel.isSupported()) << joined(sel.unsupported).toStdString();
}

// Mimic Vat / Myr Welder: the same reference in a shares test (sharesCardTypeWith, SharesCMCWith, SharesColorWith).
TEST(T813EffectMemory, ImprintedExiledWithSourceInSharesTests)
{
    for (const char *test : {"SharesCMCWith", "sharesCardTypeWith", "sharesNameWith", "SharesColorWith",
                             "sharesCreatureTypeWith", "sharesLandTypeWith"}) {
        const QString prop = QStringLiteral("%1 Imprinted.ExiledWithSource").arg(QLatin1String(test));
        const ValidSelector selector = ValidSelector::parse(QStringLiteral("Card.") + prop);
        EXPECT_TRUE(selector.isSupported()) << test << ": " << joined(selector.unsupported).toStdString();
        // The plain reference is read the same way.
        EXPECT_TRUE(ValidSelector::parse(QStringLiteral("Card.%1 Imprinted").arg(QLatin1String(test))).isSupported())
            << test;
    }
}
