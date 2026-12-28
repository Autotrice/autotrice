// t8-630: zone-move selection options. AnyNumber$ True on a graveyard pick ("put any number of land cards from among
// the milled cards onto the battlefield"), and the TopThirdOfLibrary search. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const QString &text)
{
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    QStringList reasons = s.vetoReasons;
    for (const AbilitySupport &ability : s.abilities) {
        reasons.append(ability.reasons);
    }
    return reasons;
}

QStringList spell(const char *ability, const char *extra = "")
{
    return reasonsOf(QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ %1\n%2")
                         .arg(QString::fromLatin1(ability), QString::fromLatin1(extra)));
}
} // namespace

// Mill, then put any number of the milled lands onto the battlefield tapped.
TEST(T8630ZoneMoveSelectionOptions, AnyNumberFromMilledCardsIsSupported)
{
    const char *extra = "SVar:DBPut:DB$ ChangeZone | Origin$ Graveyard,Exile | Destination$ Battlefield | "
                        "ChangeType$ Land.IsRemembered | Tapped$ True | Hidden$ True | ChangeNum$ Z | AnyNumber$ "
                        "True | SubAbility$ DBClean\n"
                        "SVar:DBClean:DB$ Cleanup | ClearRemembered$ True\n"
                        "SVar:Z:Count$ValidGraveyard Land.YouOwn+IsRemembered\n";
    EXPECT_TRUE(spell("Mill | Defined$ You | NumCards$ 3 | RememberMilled$ True | SubAbility$ DBPut", extra).isEmpty());
}

TEST(T8630ZoneMoveSelectionOptions, AnyNumberOnASingleZoneGraveyardPickIsSupported)
{
    EXPECT_TRUE(spell("ChangeZone | Origin$ Graveyard | Destination$ Hand | ChangeType$ Creature.YouOwn | Hidden$ "
                      "True | AnyNumber$ True")
                    .isEmpty());
}

TEST(T8630ZoneMoveSelectionOptions, AnyNumberOtherValueStaysManual)
{
    EXPECT_TRUE(spell("ChangeZone | Origin$ Graveyard | Destination$ Hand | ChangeType$ Creature.YouOwn | Hidden$ "
                      "True | AnyNumber$ False")
                    .contains("param:ChangeZone.AnyNumber"));
}

TEST(T8630ZoneMoveSelectionOptions, AnyNumberStaysManualOnOtherOrigins)
{
    EXPECT_TRUE(spell("ChangeZone | Origin$ Exile | Destination$ Hand | ChangeType$ Card | Hidden$ True | "
                      "AnyNumber$ True")
                    .contains("param:ChangeZone.AnyNumber"));
}

// Assemble the Team's shape: only the top third of the library is searched.
TEST(T8630ZoneMoveSelectionOptions, TopThirdSearchIsSupported)
{
    EXPECT_TRUE(spell("ChangeZone | ChooseFromDefined$ TopThirdOfLibrary | Shuffle$ True | Origin$ Library | "
                      "ChangeNum$ 1 | Destination$ Hand | ChangeType$ Card | Mandatory$ True")
                    .isEmpty());
}
