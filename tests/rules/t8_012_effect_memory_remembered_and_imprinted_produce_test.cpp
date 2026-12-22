// T8-012 EFFECT-MEMORY: the producer and value forms of Remembered / Imprinted memory (part 2 of 3).
// One mechanism, cut by key: the shared chain flow credits a link whose spliced branch runs on the objects it
// produced (TwoPiles hands each pile to its branch as Remembered), and the Bookkeeping memory link reads
// ForgetObjects$ through the same Defined reader as RememberObjects$.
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

// Cyclopean Tomb / Splintering Wind: the Bookkeeping link forgets an object an earlier link kept.
TEST(T8_012EffectMemoryTest, BookkeepingForgetsRememberedObjects)
{
    const QStringList reasons = reasonsOf("Bookkeeping | ForgetObjects$ TriggeredCard");
    EXPECT_FALSE(has(reasons, "param:Bookkeeping.ForgetObjects")) << reasons.join(',').toStdString();
}

// Cyclopean Tomb: the chosen card is dropped from memory through the shared Defined reader.
TEST(T8_012EffectMemoryTest, BookkeepingForgetsChosenCard)
{
    const QStringList reasons = reasonsOf("Bookkeeping | ForgetObjects$ ChosenCard");
    EXPECT_FALSE(has(reasons, "param:Bookkeeping.ForgetObjects")) << reasons.join(',').toStdString();
}

// Creeping Dread: the cards an earlier link imprinted are dropped again.
TEST(T8_012EffectMemoryTest, BookkeepingForgetsImprinted)
{
    const QStringList reasons = reasonsOf("Bookkeeping | ForgetObjects$ Imprinted");
    EXPECT_FALSE(has(reasons, "param:Bookkeeping.ForgetObjects")) << reasons.join(',').toStdString();
}

// A form the shared Defined reader cannot name stays manual.
TEST(T8_012EffectMemoryTest, BookkeepingForgetUnreadableFormStaysManual)
{
    const QStringList reasons = reasonsOf("Bookkeeping | ForgetObjects$ NotARealForm");
    EXPECT_FALSE(reasons.isEmpty());
}

// Do or Die: the chosen pile is handed to the branch as the cards it remembers, so a Destroy of
// `Defined$ Remembered` runs on it (the TwoPiles link itself still refuses its own target forms).
TEST(T8_012EffectMemoryTest, TwoPilesBranchReadsItsPileAsRemembered)
{
    const QStringList reasons =
        reasonsOf("TwoPiles | ValidTgts$ Player | Separator$ You | ValidCards$ Creature | ChosenPile$ DBDestroy | "
                  "UnchosenPile$ DBTap",
                  "SVar:DBDestroy:DB$ Destroy | Defined$ Remembered | NoRegen$ True\n"
                  "SVar:DBTap:DB$ Tap | Defined$ Remembered");
    EXPECT_FALSE(has(reasons, "defined:Destroy.Remembered-without-producer")) << reasons.join(',').toStdString();
    EXPECT_FALSE(has(reasons, "defined:Tap.Remembered-without-producer")) << reasons.join(',').toStdString();
}

// Without the pile frame the same branch stays refused: nothing before it remembered a card.
TEST(T8_012EffectMemoryTest, APlainBranchStillNeedsAProducer)
{
    const QStringList reasons =
        reasonsOf("GenericChoice | Choices$ DBDestroy", "SVar:DBDestroy:DB$ Destroy | Defined$ Remembered");
    EXPECT_TRUE(has(reasons, "defined:Destroy.Remembered-without-producer")) << reasons.join(',').toStdString();
}
