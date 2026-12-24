// T8-177 KEY-VALIDCARDS-PARAM-ACROSS-2-EFFECTS: `ValidCards$` on the effects that read it as a card set, one case per
// form the coverage dump named. A failure prints the reasons the script still gets, so it names what is missing.
// Forms that stay manual are asserted as such: they are carried in the PR's `## Next` / `## Still manual` sections.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const char *script)
{
    const FaceSupport support = checkSupport(CardScript::parse(QString::fromLatin1(script)).faces[0]);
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

/// A TwoPiles with the pile branches the handler splices, so the chain after it is checked too.
QString twoPiles(const char *extra, const char *zone = "Battlefield")
{
    return QStringLiteral("Name:Test Piles\nManaCost:1\nTypes:Sorcery\n"
                          "A:SP$ TwoPiles | Defined$ You | Separator$ You | Chooser$ Opponent | ChosenPile$ DBChosen | "
                          "UnchosenPile$ DBUnchosen | %1 | Zone$ %2\n"
                          "SVar:DBChosen:DB$ ChangeZone | Defined$ Remembered | Destination$ Exile\n"
                          "SVar:DBUnchosen:DB$ ChangeZone | Defined$ Remembered | Destination$ Hand\n")
        .arg(QString::fromLatin1(extra), QString::fromLatin1(zone));
}

QString repeatEachTwoPiles(const char *valid)
{
    return QStringLiteral("Name:Test Repeat Piles\nManaCost:1\nTypes:Sorcery\n"
                          "A:SP$ RepeatEach | RepeatPlayers$ Opponent | RepeatSubAbility$ DBTwoPiles\n"
                          "SVar:DBTwoPiles:DB$ TwoPiles | Defined$ Remembered | Separator$ Remembered | Chooser$ You | "
                          "RememberChosen$ True | ValidCards$ %1 | Zone$ Battlefield\n")
        .arg(QString::fromLatin1(valid));
}
} // namespace

// Death or Glory: the piles show the creature cards of a graveyard.
TEST(T8KeyValidCardsParam, TwoPilesReadsACreatureSetInAGraveyard)
{
    const QStringList reasons = reasonsOf(qPrintable(twoPiles("ValidCards$ Creature", "Graveyard")));
    EXPECT_FALSE(has(reasons, "param:TwoPiles.ValidCards")) << reasons.join(',').toStdString();
}

// Liliana of the Veil: the piles show every permanent of a battlefield.
TEST(T8KeyValidCardsParam, TwoPilesReadsAPermanentSet)
{
    const QStringList reasons = reasonsOf(qPrintable(twoPiles("ValidCards$ Permanent")));
    EXPECT_FALSE(has(reasons, "param:TwoPiles.ValidCards")) << reasons.join(',').toStdString();
}

// The attacking creature of the activator: a combat relation the sweep fills for each permanent it scans.
TEST(T8KeyValidCardsParam, TwoPilesReadsAttackingCreaturesYouControl)
{
    const QStringList reasons = reasonsOf(qPrintable(twoPiles("ValidCards$ Creature.attacking+YouCtrl")));
    EXPECT_FALSE(has(reasons, "param:TwoPiles.ValidCards")) << reasons.join(',').toStdString();
}

// Make an Example / Stand or Fall: the TwoPiles handler separates the remembered cards or `DefinedCards$` and never
// reads ValidCards$, so inside a RepeatEach the resolver refuses the link and the check says so (#2527).
TEST(T8KeyValidCardsParam, RepeatEachTwoPilesValidCardsStaysManual)
{
    const QStringList reasons =
        reasonsOf(qPrintable(repeatEachTwoPiles("Creature.withoutFlying+RememberedPlayerCtrl")));
    EXPECT_TRUE(has(reasons, "repeat:TwoPiles.ValidCards")) << reasons.join(',').toStdString();
    EXPECT_FALSE(has(reasons, "param:TwoPiles.ValidCards")) << reasons.join(',').toStdString();
}

// Kardum, Patron of Flames: Forge's PutCounter never reads ValidCards$, and `Self` is exactly the subject the link
// already acts on (parse() fills the implicit Defined$ Self) when it names no target and no Choices$ pick.
TEST(T8KeyValidCardsParam, PutCounterValidCardsSelfIsTheDefaultSubject)
{
    const QStringList reasons = reasonsOf("Name:Test Counter\nManaCost:1\nTypes:Instant\n"
                                          "A:SP$ PutCounter | CounterType$ P1P1 | CounterNum$ 1 | ValidCards$ Self\n");
    EXPECT_FALSE(has(reasons, "param:PutCounter.ValidCards")) << reasons.join(',').toStdString();
}

// A card already fixed by Defined$ keeps its own subject: ValidCards$ would be dropped, so it stays manual.
TEST(T8KeyValidCardsParam, PutCounterValidCardsBesideDefinedStaysManual)
{
    const QStringList reasons = reasonsOf("Name:Test Counter\nManaCost:1\nTypes:Instant\n"
                                          "A:SP$ PutCounter | CounterType$ P1P1 | CounterNum$ 1 | ValidCards$ Self | "
                                          "Defined$ Remembered\n");
    EXPECT_TRUE(has(reasons, "param:PutCounter.ValidCards")) << reasons.join(',').toStdString();
}

// Any other set would be silently dropped by the effect, which acts on its own subject: that stays manual.
TEST(T8KeyValidCardsParam, PutCounterValidCardsOtherSetStaysManual)
{
    const QStringList reasons = reasonsOf("Name:Test Counter\nManaCost:1\nTypes:Instant\n"
                                          "A:SP$ PutCounter | CounterType$ P1P1 | CounterNum$ 1 | "
                                          "ValidCards$ Creature.YouCtrl\n");
    EXPECT_TRUE(has(reasons, "param:PutCounter.ValidCards")) << reasons.join(',').toStdString();
}
