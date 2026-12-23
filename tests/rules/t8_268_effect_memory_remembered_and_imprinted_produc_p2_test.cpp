// T8-268 (part 2 of 4): Effect memory, Remembered and Imprinted: the producer and value forms.
// The Bookkeeping memory link reads ValidAll / ValidHand sets (and the memory references inside them),
// CopyPermanent copies the Imprinted record, and a player TargetOnly remembered feeds a later Dig.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport support = checkSupport(CardScript::parse(text).faces[0]);
    QStringList all;
    for (const AbilitySupport &a : support.abilities) {
        all.append(a.reasons);
    }
    return all;
}

bool has(const QStringList &reasons, const char *reason)
{
    return reasons.contains(QString::fromLatin1(reason));
}
} // namespace

// Prototype Portal / Soul Foundry: the cards imprinted on the source are named by the Imprinted record.
TEST(T8268EffectMemoryTest, CopyPermanentCopiesTheImprintedRecord)
{
    const QStringList reasons = reasonsOf("CopyPermanent | Defined$ Imprinted.ExiledWithSource");
    EXPECT_FALSE(has(reasons, "defined:CopyPermanent.Imprinted.ExiledWithSource")) << reasons.join(',').toStdString();
}

// Creeping Dread: the remembered cards you control are imprinted.
TEST(T8268EffectMemoryTest, BookkeepingImprintsRememberedCardsYouControl)
{
    const QStringList reasons = reasonsOf("Bookkeeping | ImprintCards$ ValidAll Card.IsRemembered+YouCtrl");
    EXPECT_FALSE(has(reasons, "defined:Bookkeeping.ValidAll Card.IsRemembered+YouCtrl"))
        << reasons.join(',').toStdString();
}

// Timesifter: the remembered card with the greatest mana value is imprinted.
TEST(T8268EffectMemoryTest, BookkeepingImprintsTheGreatestRememberedManaValue)
{
    const QStringList reasons = reasonsOf("Bookkeeping | ImprintCards$ ValidAll Card.greatestRememberedCMC");
    EXPECT_FALSE(has(reasons, "defined:Bookkeeping.ValidAll Card.greatestRememberedCMC"))
        << reasons.join(',').toStdString();
}

// Stronghold Gambit: a zone-scoped Valid form names the cards of that zone.
TEST(T8268EffectMemoryTest, BookkeepingForgetsAValidHandSet)
{
    const QStringList reasons = reasonsOf("Bookkeeping | ForgetObjects$ ValidHand Card.nonCreature+IsRemembered");
    EXPECT_FALSE(has(reasons, "defined:Bookkeeping.ValidHand Card.nonCreature+IsRemembered"))
        << reasons.join(',').toStdString();
}

// An unreadable selector inside ValidAll is still reported.
TEST(T8268EffectMemoryTest, AnUnreadableValidAllSelectorStaysManual)
{
    const QStringList reasons = reasonsOf("Bookkeeping | ImprintCards$ ValidAll Card.NoSuchProperty");
    EXPECT_TRUE(has(reasons, "valid:NoSuchProperty")) << reasons.join(',').toStdString();
}

// Timmerian Fiends: TargetOnly remembers the target's controller, and a later Dig names that player.
TEST(T8268EffectMemoryTest, ARememberedPlayerFeedsALaterDig)
{
    const QStringList reasons =
        reasonsOf("TargetOnly | ValidTgts$ Artifact | ImprintCards$ Targeted | RememberObjects$ TargetedController | "
                  "SubAbility$ DBDig",
                  "SVar:DBDig:DB$ Dig | Defined$ Player.IsRemembered | DigNum$ 1 | ChangeNum$ All | "
                  "DestinationZone$ Ante | RememberChanged$ True | Optional$ True | "
                  "PromptToSkipOptionalAbility$ True");
    EXPECT_FALSE(has(reasons, "defined:Dig.Player.IsRemembered-without-producer")) << reasons.join(',').toStdString();
}

// Without a link that remembers a player the same Dig is refused.
TEST(T8268EffectMemoryTest, ADigOfAnUnrememberedPlayerStaysManual)
{
    const QStringList reasons = reasonsOf("Dig | Defined$ Player.IsRemembered | DigNum$ 1 | ChangeNum$ All");
    EXPECT_TRUE(has(reasons, "defined:Dig.Player.IsRemembered-without-producer")) << reasons.join(',').toStdString();
}
