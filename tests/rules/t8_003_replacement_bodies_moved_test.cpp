// T8-003-REPLACEMENT-BODIES-MOVED: `Event$ Moved` bodies that send the card elsewhere with counters
// (`WithCountersType$` / `WithCountersAmount$` on the ChangeZone body). Made-up cards only (Forge's syntax, no real
// card scripts).

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/replacement_spec.h>

using namespace rules;

namespace
{
struct Parsed
{
    CardFace face;
    ReplacementSpec spec;
};

Parsed parseCard(const QString &line, const QString &body = QString())
{
    Parsed p;
    p.face.replacements.append(ScriptAbility::parse(line));
    const QString name = p.face.replacements[0].param(QStringLiteral("ReplaceWith")).trimmed();
    if (!body.isEmpty()) {
        p.face.svars.insert(name.isEmpty() ? QStringLiteral("X") : name, body);
    }
    p.spec = ReplacementSpec::parse(p.face, p.face.replacements[0]);
    return p;
}

QString why(const ReplacementSpec &s)
{
    return QStringLiteral("kind=%1 label=%2 moveBody=%3")
        .arg(int(s.kind))
        .arg(s.label, s.moveBody().reasons.join(QLatin1Char(',')));
}
} // namespace

TEST(T8_003ReplacementBodiesMoved, ExileWithCountersIsApplied)
{
    // Darigaaz Reincarnated: "if CARDNAME would die, exile it with three egg counters on it".
    const Parsed p =
        parseCard("Event$ Moved | ActiveZones$ Battlefield | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ "
                  "Card.Self | ReplaceWith$ Exile",
                  "DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile | Defined$ ReplacedCard | "
                  "WithCountersType$ EGG | WithCountersAmount$ 3");
    EXPECT_EQ(p.spec.kind, ReplacementSpec::MoveBodyLine) << why(p.spec).toStdString();
    EXPECT_TRUE(p.spec.moveBody().supported()) << why(p.spec).toStdString();
    EXPECT_EQ(p.spec.moveBody().newDestination, "Exile");
    EXPECT_EQ(p.spec.moveBody().counterType, "EGG");
    EXPECT_EQ(p.spec.moveBody().counterAmount, 3);
    EXPECT_TRUE(p.spec.moveBody().hasFollowUp());
}

TEST(T8_003ReplacementBodiesMoved, ExileWithCountersDefaultsToOne)
{
    // Dauthi Voidwalker: "exile it with a void counter on it": the amount is left out.
    const Parsed p =
        parseCard("Event$ Moved | ActiveZones$ Battlefield | Destination$ Graveyard | ValidCard$ Card.!token+OppOwn | "
                  "ReplaceWith$ Exile",
                  "DB$ ChangeZone | Hidden$ True | Origin$ All | Destination$ Exile | Defined$ ReplacedCard | "
                  "WithCountersType$ VOID");
    EXPECT_EQ(p.spec.kind, ReplacementSpec::MoveBodyLine) << why(p.spec).toStdString();
    EXPECT_EQ(p.spec.moveBody().counterType, "VOID");
    EXPECT_EQ(p.spec.moveBody().counterAmount, 1);
}

TEST(T8_003ReplacementBodiesMoved, CounterTypeFromTheSourceStaysManual)
{
    // The counter type is read off another card's counters (`EachFromSource`), which the move body does not do.
    const Parsed p =
        parseCard("Event$ Moved | ActiveZones$ Battlefield | ValidCard$ Creature.YouCtrl+Other | Destination$ "
                  "Battlefield | ReplaceWith$ EnterWithCounters",
                  "DB$ PutCounter | ETB$ True | CounterType$ EachFromSource | EachFromSource$ Self | Defined$ "
                  "ReplacedCard | CounterNum$ 1");
    EXPECT_NE(p.spec.kind, ReplacementSpec::MoveBodyLine) << why(p.spec).toStdString();
}

TEST(T8_003ReplacementBodiesMoved, CounterAmountExpressionStaysManual)
{
    // An amount the move body cannot work out at plan time (a variable) keeps the line manual.
    const Parsed p =
        parseCard("Event$ Moved | ActiveZones$ Battlefield | ValidCard$ Creature.YouCtrl | Destination$ Battlefield | "
                  "ReplaceWith$ ExtraCounter",
                  "DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile | Defined$ ReplacedCard | "
                  "WithCountersType$ P1P1 | WithCountersAmount$ X");
    EXPECT_NE(p.spec.kind, ReplacementSpec::MoveBodyLine) << why(p.spec).toStdString();
    EXPECT_FALSE(p.spec.moveBody().reasons.isEmpty()) << why(p.spec).toStdString();
}

TEST(T8_003ReplacementBodiesMoved, CounterAmountWithoutTypeStaysManual)
{
    // WithCountersAmount alone names no counter to put.
    const Parsed p =
        parseCard("Event$ Moved | ActiveZones$ Battlefield | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ "
                  "Card.Self | ReplaceWith$ Exile",
                  "DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile | Defined$ ReplacedCard | "
                  "WithCountersAmount$ 2");
    EXPECT_NE(p.spec.kind, ReplacementSpec::MoveBodyLine) << why(p.spec).toStdString();
    EXPECT_FALSE(p.spec.moveBody().reasons.isEmpty()) << why(p.spec).toStdString();
}
