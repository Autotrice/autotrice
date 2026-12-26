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

namespace
{
QStringList cardReasons(const char *text)
{
    const FaceSupport s = checkSupport(CardScript::parse(QString::fromLatin1(text)).faces[0]);
    QStringList out;
    for (const AbilitySupport &a : s.abilities) {
        out += a.reasons;
    }
    return out;
}
} // namespace

// Upkeep token then an immediate trigger returning an Aura/Equipment attached to that token (Forum Filibuster).
TEST(T8800ChangeZoneChooser, UpkeepTokenThenReturnAttachedToIt)
{
    EXPECT_EQ(cardReasons(
                  "Name:Test A\nManaCost:3 W W\nTypes:Enchantment\n"
                  "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigToken\n"
                  "SVar:TrigToken:DB$ Token | TokenScript$ wb_2_1_inkling_flying | RememberOriginalTokens$ True | "
                  "TokenOwner$ You | SubAbility$ DBImmediateTrig\n"
                  "SVar:DBImmediateTrig:DB$ ImmediateTrigger | TriggerAmount$ Remembered$Amount | "
                  "RememberObjects$ Remembered | RememberEach$ True | Execute$ TrigReturn | SubAbility$ DBCleanup\n"
                  "SVar:TrigReturn:DB$ ChangeZone | ValidTgts$ Aura.YouOwn,Equipment.YouOwn | TargetMin$ 0 | "
                  "TargetMax$ 1 | Origin$ Graveyard | Destination$ Battlefield | AttachedTo$ DelayTriggerRememberedLKI\n"
                  "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"),
              QStringList{});
}

// Retether: each Aura picks its own creature host; still manual.
TEST(T8800ChangeZoneChooser, ReturnEachAuraAttachedToACreatureStaysManual)
{
    EXPECT_FALSE(cardReasons("Name:Test B\nManaCost:3 W\nTypes:Sorcery\n"
                          "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | Defined$ ValidGraveyard "
                          "Aura.YouOwn | AttachedTo$ Creature\n")
                     .isEmpty());
}

// Elite Spellbinder's look-and-exile.
TEST(T8800ChangeZoneChooser, LookAtOpponentHandExile)
{
    EXPECT_EQ(cardReasons("Name:Test C\nManaCost:2 W\nTypes:Creature Dragon\nPT:3/1\n"
                          "T:Mode$ ChangesZone | ValidCard$ Card.Self | Destination$ Battlefield | Execute$ TrigChangeZone\n"
                          "SVar:TrigChangeZone:DB$ ChangeZone | ValidTgts$ Opponent | Chooser$ You | ChangeType$ "
                          "Card.nonLand | Origin$ Hand | Destination$ Exile | Imprint$ True\n"),
              QStringList{});
}

// Lynde's delayed return attached to you.
TEST(T8800ChangeZoneChooser, DelayedCurseReturnAttachedToYou)
{
    EXPECT_EQ(cardReasons(
                  "Name:Test D\nManaCost:1 U B R\nTypes:Creature Human\nPT:2/4\n"
                  "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Curse.YouOwn | "
                  "Execute$ TrigDelayedTrig\n"
                  "SVar:TrigDelayedTrig:DB$ DelayedTrigger | Mode$ Phase | Phase$ End Of Turn | Execute$ TrigReturn | "
                  "RememberObjects$ TriggeredNewCardLKICopy\n"
                  "SVar:TrigReturn:DB$ ChangeZone | Defined$ DelayTriggerRememberedLKI | Origin$ Graveyard | "
                  "Destination$ Battlefield | AttachedToPlayer$ You\n"),
              QStringList{});
}

// Attached to you is read only for a remembered graveyard return; others stay manual.
TEST(T8800ChangeZoneChooser, AttachedToPlayerYouIsReadOnlyForARememberedGraveyardReturn)
{
    EXPECT_FALSE(supported("Origin$ Library | Destination$ Battlefield | ChangeType$ Aura.Curse | ChangeNum$ 1 | "
                           "AttachedToPlayer$ You"));
    EXPECT_FALSE(supported("Defined$ Remembered | Origin$ Exile | Destination$ Battlefield | AttachedToPlayer$ You"));
    EXPECT_TRUE(supported("Defined$ Remembered | Origin$ Graveyard | Destination$ Battlefield | AttachedToPlayer$ You"));
}
