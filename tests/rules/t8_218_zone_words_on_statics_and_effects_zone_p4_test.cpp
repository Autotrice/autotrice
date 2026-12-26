// t8-218 (part 4): zone words on ChangeZone destinations. A move names where its card goes; these pin the
// destinations the shared reader accepts and the shapes that stay manual.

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

bool has(const QStringList &reasons, const char *reason)
{
    return reasons.contains(QString::fromLatin1(reason));
}

std::string joined(const QStringList &reasons)
{
    return reasons.join(QStringLiteral(", ")).toStdString();
}

} // namespace

// ---------------------------------------------------------------- Destination$ Library

TEST(T8_218ZoneWordsP4, LibrarySearchThatLeavesThePickInTheLibraryIsRead)
{
    // Sterling Grove: search for an enchantment, reveal it, shuffle and put it on top. No LibraryPosition$: the
    // pick goes back on top of the shuffled library.
    const QStringList reasons =
        reasonsOf("AB$ ChangeZone | Origin$ Library | Destination$ Library | ChangeType$ Enchantment | ChangeNum$ 1");
    EXPECT_TRUE(reasons.isEmpty()) << joined(reasons);
}

TEST(T8_218ZoneWordsP4, RememberedLibraryCardPutBackOnTopStaysManual)
{
    // Loyal Inventor: the remembered card goes back on top when the count is zero. Missing: the remembered-library
    // path reads only a battlefield, hand or graveyard destination, not a library position.
    const QStringList reasons = reasonsOf("DB$ ChangeZone | Defined$ Remembered | Origin$ Library | "
                                          "Destination$ Library | LibraryPosition$ 0 | ConditionCheckSVar$ X | "
                                          "ConditionSVarCompare$ LE0");
    EXPECT_TRUE(has(reasons, "zone:ChangeZone.Destination.Library")) << joined(reasons);
}

// ---------------------------------------------------------------- Destination$ Command

TEST(T8_218ZoneWordsP4, DefinedCardReturnsToTheCommandZone)
{
    // Hellkite Courser: the delayed trigger returns the commander it put onto the battlefield. The trigger's Execute$
    // chain is read as a whole: the delayed trigger's remembered card is the `Remembered` the return moves.
    const QString script = QStringLiteral(
        "Name:Test Hellkite\nManaCost:4 R R\nTypes:Creature Dragon\nPT:6/5\nK:Flying\n"
        "T:Mode$ ChangesZone | ValidCard$ Card.Self | Origin$ Any | Destination$ Battlefield | Execute$ TrigChangeZone "
        "| "
        "OptionalDecider$ You\n"
        "SVar:TrigChangeZone:DB$ ChangeZone | ChangeType$ Card.IsCommander+YouOwn | ChangeNum$ 1 | Mandatory$ True | "
        "Origin$ Command | Destination$ Battlefield | Hidden$ True | RememberChanged$ True | SubAbility$ DBAnimate\n"
        "SVar:DBAnimate:DB$ Animate | Keywords$ Haste | Defined$ Remembered | Duration$ Permanent | SubAbility$ "
        "DBDelTrig\n"
        "SVar:DBDelTrig:DB$ DelayedTrigger | Mode$ Phase | Phase$ End of Turn | Execute$ TrigReturn | "
        "RememberObjects$ RememberedLKI | SubAbility$ DBCleanup\n"
        "SVar:TrigReturn:DB$ ChangeZone | Origin$ Battlefield | Destination$ Command | Defined$ "
        "DelayTriggerRememberedLKI\n"
        "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n");
    const FaceSupport support = checkSupport(CardScript::parse(script).faces[0]);
    QStringList reasons = support.vetoReasons;
    for (const AbilitySupport &ability : support.abilities) {
        reasons.append(ability.reasons);
    }
    EXPECT_TRUE(reasons.isEmpty()) << joined(reasons);
}

// ---------------------------------------------------------------- Still manual
// Each pins the exact reason a card below still raises. The PR names what is missing for each.

TEST(T8_218ZoneWordsP4, TargetedCardWithoutOriginStaysManual)
{
    // Underdark Rift: put the targeted permanent into its owner's library X cards from the top. Missing: the server
    // reads a targeted library position only for a battlefield origin, not for an origin-less targeted move.
    const QStringList reasons =
        reasonsOf("DB$ ChangeZone | Defined$ Targeted | Destination$ Library | LibraryPosition$ X");
    EXPECT_TRUE(has(reasons, "zone:ChangeZone.Origin.(none)")) << joined(reasons);
}

TEST(T8_218ZoneWordsP4, TargetedTwoZoneOriginStaysManual)
{
    // Angel of Serenity: exile up to three creature cards from battlefields and graveyards. Missing: the server picks
    // one origin for the whole targeted link (the first), so a graveyard card would be planned as a battlefield one.
    const QStringList reasons = reasonsOf("DB$ ChangeZone | TargetMin$ 0 | TargetMax$ 3 | ValidTgts$ Creature.Other | "
                                          "Origin$ Battlefield,Graveyard | Destination$ Exile | RememberChanged$ True");
    EXPECT_TRUE(has(reasons, "zone:ChangeZone.Origin.Battlefield")) << joined(reasons);
    EXPECT_TRUE(has(reasons, "zone:ChangeZone.Origin.Graveyard")) << joined(reasons);
}

TEST(T8_218ZoneWordsP4, ChosenCardWithoutOriginIsReadWhereItsAmountCannotBeWorkedOut)
{
    // Chief Montgomery Scott: the chosen card enters with counters. t8-930 reads the chosen card from wherever it sits
    // (hand or library), so the missing origin is no longer a reason; an amount `X` with no SVar to read it from
    // still is.
    const QStringList reasons = reasonsOf("DB$ ChangeZone | Destination$ Battlefield | Defined$ ChosenCard | "
                                          "WithCountersType$ P1P1,CHARGE | WithCountersAmount$ X");
    EXPECT_FALSE(has(reasons, "zone:ChangeZone.Origin.(none)")) << joined(reasons);
    EXPECT_TRUE(has(reasons, "param:ChangeZone.WithCounters")) << joined(reasons);
}
