// Symbolic stat comparisons (cmcEQX / cmcLEY / powerEQX ...), negated attributes, shares-color references and
// the Remembered / IsTriggerRemembered / TriggeredCards selectors. Facts are made up; no card names from any set.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{
CardFacts creature()
{
    CardFacts f;
    f.typesKnown = true;
    f.types = {QStringLiteral("Creature")};
    return f;
}
} // namespace

TEST(ValidSelectorStatX, SymbolicStatComparisonsReadX)
{
    for (const char *form : {"Card.cmcEQX", "Card.cmcLEX", "Card.cmcGEX", "Creature.powerEQX", "Creature.toughnessLEX",
                             "Card.basePowerGEX", "Card.baseToughnessLTX", "Card.numColorsEQX"}) {
        const ValidSelector s = ValidSelector::parse(QString::fromLatin1(form), {.allowX = true});
        EXPECT_TRUE(s.isSupported()) << form << " -> " << s.unsupported.join(QLatin1Char(',')).toStdString();
        EXPECT_TRUE(s.usesX()) << form;
        EXPECT_EQ(s.xVar, QStringLiteral("X")) << form;
    }
    // Without a caller that reads X the forms stay unsupported and are named.
    EXPECT_FALSE(ValidSelector::parse(QStringLiteral("Card.cmcEQX")).isSupported());

    CardFacts bear = creature();
    bear.powerKnown = true;
    bear.power = 3;
    bear.toughness = 3;
    bear.cmcKnown = true;
    bear.cmc = 3;
    const ValidSelector eq = ValidSelector::parse(QStringLiteral("Creature.powerEQX"), {.allowX = true});
    EXPECT_EQ(eq.matches(bear), Match::Unknown); // X not bound
    bear.xValue = 3;
    EXPECT_EQ(eq.matches(bear), Match::Yes);
    bear.xValue = 2;
    EXPECT_EQ(eq.matches(bear), Match::No);
    const ValidSelector le = ValidSelector::parse(QStringLiteral("Creature.toughnessLEX"), {.allowX = true});
    bear.xValue = 3;
    EXPECT_EQ(le.matches(bear), Match::Yes);
    bear.xValue = 2;
    EXPECT_EQ(le.matches(bear), Match::No);
    // An unread stat stays Unknown however X is bound.
    bear.powerKnown = false;
    bear.xValue = 3;
    EXPECT_EQ(eq.matches(bear), Match::Unknown);
}

TEST(ValidSelectorStatX, YIsReadWhenTheCallerAllowsIt)
{
    ValidSelector y = ValidSelector::parse(QStringLiteral("Card.cmcLEY"), {.allowX = true, .allowY = true});
    ASSERT_TRUE(y.isSupported());
    EXPECT_EQ(y.xVar, QStringLiteral("Y"));
    CardFacts c = creature();
    c.cmcKnown = true;
    c.cmc = 2;
    EXPECT_EQ(y.matches(c), Match::Unknown);
    y.bindX(2); // bindX binds the selector's variable, X or Y
    EXPECT_EQ(y.matches(c), Match::Yes);
    y.bindX(1);
    EXPECT_EQ(y.matches(c), Match::No);
}

TEST(ValidSelectorNegated, NegatesAttributesColorsAndCastState)
{
    for (const char *form : {"Card.!Artifact", "Card.!White", "Card.!wasCastByYou", "Card.!ControlledBy Targeted",
                             "Card.!IsRemembered", "Card.!TriggeredCards", "Card.!tapped"}) {
        EXPECT_TRUE(ValidSelector::parse(QString::fromLatin1(form)).isSupported()) << form;
    }
    CardFacts c = creature();
    EXPECT_EQ(ValidSelector::parse(QStringLiteral("Card.!Artifact")).matches(c), Match::Yes);
    c.types = {QStringLiteral("Artifact")};
    EXPECT_EQ(ValidSelector::parse(QStringLiteral("Card.!Artifact")).matches(c), Match::No);
    c.types = {QStringLiteral("Creature")};

    EXPECT_EQ(ValidSelector::parse(QStringLiteral("Card.!White")).matches(c), Match::Unknown); // colours unknown
    c.colorsKnown = true;
    c.colors = {QStringLiteral("White")};
    EXPECT_EQ(ValidSelector::parse(QStringLiteral("Card.!White")).matches(c), Match::No);
    c.colors = {QStringLiteral("Red")};
    EXPECT_EQ(ValidSelector::parse(QStringLiteral("Card.!White")).matches(c), Match::Yes);

    EXPECT_EQ(ValidSelector::parse(QStringLiteral("Card.!wasCastByYou")).matches(c), Match::Unknown);
    c.castFromKnown = true;
    c.youControl = true;
    EXPECT_EQ(ValidSelector::parse(QStringLiteral("Card.!wasCastByYou")).matches(c), Match::No);
    c.youControl = false;
    EXPECT_EQ(ValidSelector::parse(QStringLiteral("Card.!wasCastByYou")).matches(c), Match::Yes);

    EXPECT_EQ(ValidSelector::parse(QStringLiteral("Card.!ControlledBy Targeted")).matches(c), Match::Unknown);
    c.targetPlayerKnown = true;
    c.controlledByTarget = false;
    EXPECT_EQ(ValidSelector::parse(QStringLiteral("Card.!ControlledBy Targeted")).matches(c), Match::Yes);
    c.controlledByTarget = true;
    EXPECT_EQ(ValidSelector::parse(QStringLiteral("Card.!ControlledBy Targeted")).matches(c), Match::No);
}

TEST(ValidSelectorRemembered, RememberedAndIsTriggerRememberedReadTheRememberedFact)
{
    for (const char *form : {"Card.Remembered", "Card.!Remembered", "Card.IsTriggerRemembered",
                             "Card.!IsTriggerRemembered", "Card.IsRemembered", "Card.!IsRemembered"}) {
        EXPECT_TRUE(ValidSelector::parse(QString::fromLatin1(form)).isSupported()) << form;
    }
    CardFacts c = creature();
    const ValidSelector remembered = ValidSelector::parse(QStringLiteral("Card.Remembered"));
    EXPECT_EQ(remembered.matches(c), Match::Unknown); // nothing remembered the card for this effect
    c.rememberedKnown = true;
    EXPECT_EQ(remembered.matches(c), Match::No);
    c.isRemembered = true;
    EXPECT_EQ(remembered.matches(c), Match::Yes);
    EXPECT_EQ(ValidSelector::parse(QStringLiteral("Card.IsTriggerRemembered")).matches(c), Match::Yes);
    EXPECT_EQ(ValidSelector::parse(QStringLiteral("Card.!Remembered")).matches(c), Match::No);
    EXPECT_EQ(ValidSelector::parse(QStringLiteral("Card.!IsTriggerRemembered")).matches(c), Match::No);
}

TEST(ValidSelectorRemembered, EffectStaticAcceptsTheRememberedAliases)
{
    const QMap<QString, QString> svars{
        {"Give", "Mode$ Continuous | Affected$ Card.Remembered | AddAbility$ Ping | AffectedZone$ Battlefield"},
        {"GiveTrig",
         "Mode$ Continuous | Affected$ Card.IsTriggerRemembered | AddAbility$ Ping | AffectedZone$ Battlefield"},
        {"Ping", "AB$ DealDamage | Cost$ T | ValidTgts$ Any | NumDmg$ 1"},
    };
    for (const char *svar : {"Give", "GiveTrig"}) {
        const QString link =
            QStringLiteral("DB$ Effect | RememberObjects$ Remembered | StaticAbilities$ %1 | Duration$ Permanent")
                .arg(QString::fromLatin1(svar));
        const EffectStaticSpec spec = EffectStaticSpec::parse(ScriptAbility::parse(link), svars);
        EXPECT_TRUE(spec.reasons.isEmpty()) << svar << ": " << spec.reasons.join(QLatin1Char(',')).toStdString();
    }
}

TEST(ValidSelectorTriggeredCards, ReadsTheBatchMembership)
{
    CardFacts c = creature();
    const ValidSelector member = ValidSelector::parse(QStringLiteral("Card.TriggeredCards"));
    EXPECT_EQ(member.matches(c), Match::Unknown); // outside a ChangesZoneAll trigger's resolve
    c.triggeredCardsKnown = true;
    EXPECT_EQ(member.matches(c), Match::No);
    EXPECT_EQ(ValidSelector::parse(QStringLiteral("Card.!TriggeredCards")).matches(c), Match::Yes);
    c.isTriggeredCardsMember = true;
    EXPECT_EQ(member.matches(c), Match::Yes);
    EXPECT_EQ(ValidSelector::parse(QStringLiteral("Card.!TriggeredCards")).matches(c), Match::No);
    c.triggeredCardsKnown = false;
    EXPECT_EQ(ValidSelector::parse(QStringLiteral("Card.!TriggeredCards")).matches(c), Match::Unknown);

    // As a base it still takes other properties: TriggeredCards.Artifact.
    const ValidSelector batchArtifact = ValidSelector::parse(QStringLiteral("TriggeredCards.Artifact"));
    ASSERT_TRUE(batchArtifact.isSupported());
    CardFacts artifact = c;
    artifact.triggeredCardsKnown = true;
    artifact.isTriggeredCardsMember = true;
    artifact.types = {QStringLiteral("Artifact")};
    EXPECT_EQ(batchArtifact.matches(artifact), Match::Yes);
    artifact.isTriggeredCardsMember = false;
    EXPECT_EQ(batchArtifact.matches(artifact), Match::No);
    artifact.isTriggeredCardsMember = true;
    artifact.types = {QStringLiteral("Creature")};
    EXPECT_EQ(batchArtifact.matches(artifact), Match::No);
}

TEST(ValidSelectorSharesColor, SupportedForms)
{
    for (const char *form : {"Card.SharesColorWith", "Card.SharesColorWith Self", "Card.sharesColorWith Enchanted",
                             "Card.SharesColorWith Equipped", "Creature.!SharesColorWith Targeted",
                             "Card.SharesColorWith TriggeredCard", "Card.SharesColorWith TriggeredCardLKICopy",
                             "Card.SharesColorWith ChosenCard", "Card.SharesColorWith Imprinted"}) {
        const ValidSelector parsed = ValidSelector::parse(QString::fromLatin1(form));
        EXPECT_TRUE(parsed.isSupported()) << form << " -> " << parsed.unsupported.join(QLatin1Char(',')).toStdString();
    }
    EXPECT_FALSE(ValidSelector::parse(QStringLiteral("Card.SharesColorWith Bogus")).isSupported());
}

TEST(ValidSelectorSharesColor, MatchesAgainstReferenceColors)
{
    const ValidSelector shares = ValidSelector::parse(QStringLiteral("Card.SharesColorWith Enchanted"));
    const ValidSelector notShares = ValidSelector::parse(QStringLiteral("Card.!SharesColorWith Enchanted"));
    CardFacts c = creature();
    EXPECT_EQ(shares.matches(c), Match::Unknown); // the card's colours are unknown
    c.colorsKnown = true;
    c.colors = {QStringLiteral("Red")};
    EXPECT_EQ(shares.matches(c), Match::Unknown); // the host's colours are unknown
    c.mutableCold().attachedHostColorRef.known = true;
    c.mutableCold().attachedHostColorRef.colors = {QStringLiteral("Green")};
    EXPECT_EQ(shares.matches(c), Match::No);
    EXPECT_EQ(notShares.matches(c), Match::Yes);
    c.mutableCold().attachedHostColorRef.colors = {QStringLiteral("Green"), QStringLiteral("Red")};
    EXPECT_EQ(shares.matches(c), Match::Yes);
    EXPECT_EQ(notShares.matches(c), Match::No);
    // Colourless shares no colour, even with another colourless card.
    c.colors.clear();
    c.mutableCold().attachedHostColorRef.colors.clear();
    EXPECT_EQ(shares.matches(c), Match::No);

    // Self reads the source's own colours; bare SharesColorWith is Self.
    CardFacts self = creature();
    self.isSource = true;
    self.colorsKnown = true;
    self.colors = {QStringLiteral("Blue")};
    EXPECT_EQ(ValidSelector::parse(QStringLiteral("Card.SharesColorWith")).matches(self), Match::Yes);
    EXPECT_EQ(ValidSelector::parse(QStringLiteral("Card.SharesColorWith Self")).matches(self), Match::Yes);

    // Targeted and TriggeredCard read the resolve's references.
    CardFacts refCard = creature();
    refCard.colorsKnown = true;
    refCard.colors = {QStringLiteral("Blue")};
    refCard.mutableCold().targetedColorRef.known = true;
    refCard.mutableCold().targetedColorRef.colors = {QStringLiteral("Blue")};
    EXPECT_EQ(ValidSelector::parse(QStringLiteral("Card.SharesColorWith Targeted")).matches(refCard), Match::Yes);
    refCard.mutableCold().triggeredCardColorRef.known = true;
    refCard.mutableCold().triggeredCardColorRef.colors = {QStringLiteral("Black")};
    EXPECT_EQ(ValidSelector::parse(QStringLiteral("Card.SharesColorWith TriggeredCard")).matches(refCard), Match::No);
}
