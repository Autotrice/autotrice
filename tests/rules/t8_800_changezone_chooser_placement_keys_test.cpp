// t8-800: ChangeZone Chooser$ / DefinedPlayer$ / AttachedTo$ / ExileFaceDown$ forms. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{
bool supported(const char *ability)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:B\nTypes:Sorcery\nA:SP$ ChangeZone | ") +
                         QString::fromLatin1(ability) + QLatin1Char('\n');
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}
} // namespace

// The targeted player searches their own library and graveyard (Auditore Ambush): the search reads the searcher's
// other zones as it does for the caster's own search.
TEST(T8800ChangeZoneChooser, TargetedPlayerSearchesLibraryAndGraveyardForANamedCard)
{
    EXPECT_TRUE(supported("ValidTgts$ Player | Origin$ Library | OriginAlternative$ Graveyard | Destination$ Hand | "
                          "ChangeType$ Card.namedFoo | Optional$ True | ChangeNum$ 1 | Chooser$ Targeted"));
}

// A search naming another chooser, or no chooser (the caster searching the target's zones), is still manual.
TEST(T8800ChangeZoneChooser, OtherSearchersOfSeveralZonesStayManual)
{
    EXPECT_FALSE(supported("ValidTgts$ Player | Origin$ Library | OriginAlternative$ Graveyard | Destination$ Hand | "
                           "ChangeType$ Card.namedFoo | ChangeNum$ 1"));
    EXPECT_FALSE(supported("ValidTgts$ Player | Origin$ Library | OriginAlternative$ Graveyard | Destination$ Hand | "
                           "ChangeType$ Card.namedFoo | ChangeNum$ 1 | Chooser$ Opponent"));
}

// Only the hand destination is read for that search.
TEST(T8800ChangeZoneChooser, TargetedSearchOfSeveralZonesIntoOtherZonesStaysManual)
{
    EXPECT_FALSE(supported("ValidTgts$ Player | Origin$ Library | OriginAlternative$ Graveyard | "
                           "Destination$ Battlefield | ChangeType$ Card.namedFoo | ChangeNum$ 1 | Chooser$ Targeted"));
}

// Forge writes `;` for the comma in a card name (`Card.namedEzio; Blade of Vengeance`): it names the card with a comma.
TEST(T8800ChangeZoneChooser, SemicolonInANamedSelectorStandsForTheNamesComma)
{
    const ValidSelector selector = ValidSelector::parse(QStringLiteral("Card.namedEzio; Blade of Vengeance"));
    ASSERT_TRUE(selector.isSupported());
    CardFacts facts;
    facts.nameKnown = true;
    facts.name = QStringLiteral("Ezio, Blade of Vengeance");
    EXPECT_EQ(selector.matches(facts), Match::Yes);
}
