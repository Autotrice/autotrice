// Player-picking superlatives: lowest life, most creatures, most prominent creature type. Made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/player_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const QString &text)
{
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    QStringList out;
    for (const AbilitySupport &a : s.abilities) {
        out << a.reasons;
    }
    return out;
}
} // namespace

// Loxodon Peacekeeper's shape: the chooser picks among the players tied for the least life.
TEST(T8728SelPlayerSuperlativesTest, ChoosePlayerOffersThePlayersWithTheLowestLife)
{
    const QString text =
        QStringLiteral("Name:T\nManaCost:1\nTypes:Creature Elf\nPT:1/1\n"
                       "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ G\n"
                       "SVar:G:DB$ ChoosePlayer | Defined$ You | Choices$ Player.withLowestLife | SubAbility$ D\n"
                       "SVar:D:DB$ GainControl | Defined$ Self | NewController$ Player.Chosen\n");
    EXPECT_TRUE(reasonsOf(text).isEmpty()) << reasonsOf(text).join(" ; ").toStdString();
}

TEST(T8728SelPlayerSuperlativesTest, LowestLifeParsesAsTheOtherEndOfHighestLife)
{
    const PlayerSpec low = PlayerSpec::parse(QStringLiteral("Player.withLowestLife"));
    EXPECT_EQ(low.kind, PlayerSpec::Kind::HighestLife);
    EXPECT_TRUE(low.lowestLife);
    EXPECT_FALSE(PlayerSpec::parse(QStringLiteral("Player.withMostLife")).lowestLife);
}

// No Witnesses: every player tied for the most creatures investigates.
TEST(T8728SelPlayerSuperlativesTest, InvestigateForEachPlayerWithTheMostCreatures)
{
    const QString text =
        QStringLiteral("Name:T\nManaCost:1\nTypes:Sorcery\n"
                       "A:SP$ Investigate | Num$ 1 | Defined$ Player.withMostTypeCreature | SubAbility$ D\n"
                       "SVar:D:DB$ DestroyAll | ValidCards$ Creature\n");
    EXPECT_TRUE(reasonsOf(text).isEmpty()) << reasonsOf(text).join(" ; ").toStdString();
}

// Other player words stay manual for Investigate: the server makes tokens for the "most" players only.
TEST(T8728SelPlayerSuperlativesTest, InvestigateOtherPlayerWordsStayManual)
{
    for (const char *who : {"Player.withMostTypeCreatureOnly", "Player.Opponent", "Player.controlsCreature_EQX"}) {
        const QString text = QStringLiteral("Name:T\nManaCost:1\nTypes:Sorcery\nA:SP$ Investigate | Defined$ ") +
                             QString::fromLatin1(who) + QLatin1Char('\n');
        EXPECT_FALSE(reasonsOf(text).isEmpty()) << who;
    }
}

// Adherent's Heirloom / Faceless Agent: seek a creature of the most common creature type in the library.
TEST(T8728SelPlayerSuperlativesTest, SeekTheMostProminentCreatureTypeInTheLibrary)
{
    const QString text = QStringLiteral(
        "Name:T\nManaCost:1\nTypes:Artifact\n"
        "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ S\n"
        "SVar:S:DB$ Seek | Type$ Card.Creature+MostProminentCreatureTypeInLibrary\n");
    EXPECT_TRUE(reasonsOf(text).isEmpty()) << reasonsOf(text).join(" ; ").toStdString();
}

// The property is Unknown where no effect filled the library's types, so no other reader guesses.
TEST(T8728SelPlayerSuperlativesTest, LibraryProminentTypeNeedsTheSearchedLibrary)
{
    const ValidSelector sel = ValidSelector::parse(QStringLiteral("Card.Creature+MostProminentCreatureTypeInLibrary"));
    EXPECT_TRUE(sel.isSupported());
    CardFacts facts;
    facts.typesKnown = true;
    facts.types = {QStringLiteral("Creature"), QStringLiteral("Elf")};
    EXPECT_EQ(sel.matches(facts), Match::Unknown);
    facts.libraryCreatureTypesKnown = true;
    facts.libraryProminentCreatureTypes = {QStringLiteral("Elf"), QStringLiteral("Goblin")};
    EXPECT_EQ(sel.matches(facts), Match::Yes);
    facts.libraryProminentCreatureTypes = {QStringLiteral("Goblin")};
    EXPECT_EQ(sel.matches(facts), Match::No);
}

// Joyful Stormsculptor: `OppProtect` needs the battle's protector, which the facts don't carry, so it stays Unknown.
TEST(T8728SelPlayerSuperlativesTest, OppProtectStaysUnknownWithoutAProtector)
{
    const QString text = QStringLiteral(
        "Name:T\nManaCost:1\nTypes:Creature Elf\nPT:1/1\n"
        "T:Mode$ SpellCast | ValidCard$ Card.withConvoke | ValidActivatingPlayer$ You | Execute$ D | "
        "TriggerZones$ Battlefield\n"
        "SVar:D:DB$ DamageAll | ValidPlayers$ Player.Opponent | ValidCards$ Battle.OppProtect | NumDmg$ 1\n");
    EXPECT_TRUE(reasonsOf(text).isEmpty()) << reasonsOf(text).join(" ; ").toStdString();
    const ValidSelector opp = ValidSelector::parse(QStringLiteral("Battle.OppProtect"));
    CardFacts facts;
    facts.typesKnown = true;
    facts.types = {QStringLiteral("Battle")};
    facts.youControlKnown = true;
    facts.youControl = false;
    // The controller is not the protector (CR 310.8a, 310.11a): multiplayer, stolen and controller-protected battles.
    EXPECT_EQ(opp.matches(facts), Match::Unknown);
    facts.youControl = true;
    EXPECT_EQ(opp.matches(facts), Match::Unknown);
}

// Faceless Agent: a Changeling candidate has every creature type (CR 702.73a).
TEST(T8728SelPlayerSuperlativesTest, ChangelingCandidateMatchesAnyProminentType)
{
    const ValidSelector sel = ValidSelector::parse(QStringLiteral("Card.Creature+MostProminentCreatureTypeInLibrary"));
    CardFacts facts;
    facts.typesKnown = true;
    facts.types = {QStringLiteral("Creature"), QStringLiteral("Shapeshifter")};
    facts.changeling = true;
    facts.libraryCreatureTypesKnown = true;
    facts.libraryProminentCreatureTypes = {QStringLiteral("Goblin")};
    EXPECT_EQ(sel.matches(facts), Match::Yes);
    facts.libraryProminentCreatureTypes = {};
    EXPECT_EQ(sel.matches(facts), Match::No);
}
