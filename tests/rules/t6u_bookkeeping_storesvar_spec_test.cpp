// T6u Bookkeeping notes and StoreSVar: the memory links a static chain runs and the StoreSVar expression shapes.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const char *line, const QMap<QString, QString> *svars = nullptr)
{
    return checkAbilityLink(ScriptAbility::parse(QString::fromLatin1(line)), false, svars);
}

bool supported(const char *line, const QMap<QString, QString> *svars = nullptr)
{
    return reasonsOf(line, svars).isEmpty();
}
} // namespace

TEST(BookkeepingStoresvar, CountSvarReadsAPlainAmount)
{
    // Real shape (A-Maelstrom Muse, Sigarda's Splendor): `Type$ CountSVar | Expression$ X`.
    const QMap<QString, QString> svars{{QStringLiteral("X"), QStringLiteral("Count$CardPower")}};
    EXPECT_TRUE(supported("DB$ StoreSVar | SVar$ Y | Type$ CountSVar | Expression$ X", &svars));
    EXPECT_FALSE(supported("DB$ StoreSVar | SVar$ Y | Type$ CountSVar | Expression$ Missing", &svars));
    EXPECT_FALSE(supported("DB$ StoreSVar | SVar$ Y | Type$ CountSVar | Expression$ ", &svars));
}

TEST(BookkeepingStoresvar, CountSvarOperandMayBeAnSVar)
{
    // Real shape (Spark Fiend): `Expression$ Result/Minus.Noted`, both SVars stored by earlier links.
    const QMap<QString, QString> svars{{QStringLiteral("Result"), QStringLiteral("Count$Random.1.6")},
                                       {QStringLiteral("Noted"), QStringLiteral("Number$2")}};
    EXPECT_TRUE(supported("DB$ StoreSVar | SVar$ Safe | Type$ CountSVar | Expression$ Result/Minus.Noted", &svars));
    EXPECT_TRUE(supported("DB$ StoreSVar | SVar$ Safe | Type$ CountSVar | Expression$ Result/Plus.1", &svars));
    EXPECT_FALSE(supported("DB$ StoreSVar | SVar$ Safe | Type$ CountSVar | Expression$ Result/Minus.Nope", &svars));
}

TEST(BookkeepingStoresvar, CalculateReadsAPlainAmount)
{
    // Real shape (Soulgorger Orgg, Divine Deflection): `Type$ Calculate | Expression$ X` with no operator.
    const QMap<QString, QString> svars{{QStringLiteral("X"), QStringLiteral("Count$YourLifeTotal")},
                                       {QStringLiteral("LifeAllButOne"), QStringLiteral("Count$YourLifeTotal")}};
    EXPECT_TRUE(supported("DB$ StoreSVar | SVar$ Y | Type$ Calculate | Expression$ X", &svars));
    EXPECT_TRUE(supported("DB$ StoreSVar | SVar$ Y | Type$ Calculate | Expression$ LifeAllButOne", &svars));
    EXPECT_TRUE(supported("DB$ StoreSVar | SVar$ Y | Type$ Calculate | Expression$ X/Plus.1", &svars));
    EXPECT_FALSE(supported("DB$ StoreSVar | SVar$ Y | Type$ Calculate | Expression$ Missing", &svars));
}

TEST(BookkeepingStoresvar, CountReadsForgeShorthandWithTheCountPrefix)
{
    // Real shapes (Cosima, To the Slaughter): the Count type writes `Count$` in front of the expression.
    const QMap<QString, QString> svars{{QStringLiteral("X"), QStringLiteral("Count$CardPower")}};
    EXPECT_TRUE(supported("DB$ StoreSVar | SVar$ Y | Type$ Count | Expression$ CardCounters.VOYAGE", &svars));
    EXPECT_TRUE(supported("DB$ StoreSVar | SVar$ Y | Type$ Count | Expression$ Delirium.1.0", &svars));
    EXPECT_TRUE(supported("DB$ StoreSVar | SVar$ Y | Type$ Count | Expression$ X", &svars));
    EXPECT_FALSE(supported("DB$ StoreSVar | SVar$ Y | Type$ Count | Expression$ NotAThing", &svars));
}

TEST(BookkeepingStoresvar, BookkeepingMemoryLinks)
{
    const QMap<QString, QString> svars{{QStringLiteral("X"), QStringLiteral("Count$xPaid")}};
    // RememberAll$ takes a card selector; RememberZone$ names where to look (default: the battlefield).
    EXPECT_TRUE(supported("DB$ Bookkeeping | RememberAll$ Creature", &svars));
    EXPECT_TRUE(supported("DB$ Bookkeeping | RememberAll$ Creature.cmcLEX", &svars));
    EXPECT_TRUE(supported("DB$ Bookkeeping | RememberAll$ Card.TopGraveyard | RememberZone$ Graveyard", &svars));
    EXPECT_TRUE(supported("DB$ Bookkeeping | ImprintCards$ Remembered"));
    // What the links can't read stays a reason: an unknown zone, an unparsed selector, an unknown memory form.
    EXPECT_FALSE(supported("DB$ Bookkeeping | RememberAll$ Card | RememberZone$ Sideboard"));
    EXPECT_FALSE(supported("DB$ Bookkeeping | RememberAll$ Card.UnknownProp"));
    EXPECT_FALSE(supported("DB$ Bookkeeping | ImprintCards$ Foobar"));
}

// Played in t8_175_noted_players_resolve_test.cpp.
TEST(BookkeepingStoresvar, PlayersAreNotedAndClearedByName)
{
    EXPECT_TRUE(supported("DB$ Bookkeeping | Defined$ You | NoteCards$ Self | NoteCardsFor$ BattleBolas"));
    EXPECT_TRUE(supported("DB$ Bookkeeping | ClearNotedCardsFor$ BattleBolas"));
    EXPECT_TRUE(supported("DB$ Bookkeeping | ClearNotedCardsFor$ BattleBolas,BattleUgin"));
}

TEST(BookkeepingStoresvar, BookkeepingFormsThatStayManual)
{
    // The server keeps the players noted under a name (#3261), but no noted numbers and no noted cards. A note without
    // a Defined$ player or a name stays manual too.
    for (const char *line :
         {"DB$ Bookkeeping | NoteNumber$ 2", "DB$ Bookkeeping | NoteCards$ Self | NoteCardsFor$ BattleBolas",
          "DB$ Bookkeeping | Defined$ You | NoteCards$ Remembered | NoteCardsFor$ BattleBolas",
          "DB$ Bookkeeping | Defined$ You | NoteCards$ Self",
          "DB$ Bookkeeping | Defined$ You | NoteCardsFor$ BattleBolas",
          "DB$ Bookkeeping | Defined$ You | NoteCards$ Self | NoteCardsFor$ ",
          "DB$ Bookkeeping | ClearNotedCardsFor$ "}) {
        EXPECT_FALSE(supported(line)) << line;
    }
    // #2404 made ForgetObjects$ supported, ChosenCard and Imprinted included (the server drops them from the resolve's
    // memory and the source's); a memory form the server can't read still stays manual.
    EXPECT_TRUE(supported("DB$ Bookkeeping | ForgetObjects$ ChosenCard"));
    EXPECT_FALSE(supported("DB$ Bookkeeping | ForgetObjects$ Foobar"));
}
