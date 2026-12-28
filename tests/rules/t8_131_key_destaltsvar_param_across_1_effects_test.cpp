// t8-131: `DestAltSVar$ [MANDATORY] <count expression>` / `DestAltSVarCompare$` on ChangeZone: the alternative
// destination (`DestinationAlternative$`) is taken when the expression passes the compare (default: not zero).
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList spellReasons(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    QStringList out;
    for (const AbilitySupport &a : s.abilities) {
        out.append(a.reasons);
    }
    return out;
}

bool supported(const char *ability, const char *extra = "")
{
    return spellReasons(ability, extra).isEmpty();
}

bool hasReason(const char *ability, const char *reason, const char *extra = "")
{
    return spellReasons(ability, extra).contains(QString::fromLatin1(reason));
}
} // namespace

TEST(T8_131KeyDestaltsvarParam, LibrarySearchReadsTheAlternative)
{
    // Caravan Vigil: morbid count picks the battlefield instead of the hand.
    EXPECT_TRUE(
        supported("SP$ ChangeZone | Origin$ Library | Destination$ Hand | DestinationAlternative$ Battlefield | "
                  "DestAltSVar$ Count$ThisTurnEntered_Graveyard_from_Battlefield_Creature | "
                  "ChangeType$ Land.Basic"));
    // From Father to Son: MANDATORY X, X a count expression of the face.
    EXPECT_TRUE(
        supported("SP$ ChangeZone | Origin$ Library | Destination$ Hand | DestinationAlternative$ Battlefield | "
                  "DestAltSVar$ MANDATORY X | ChangeType$ Vehicle",
                  "SVar:X:Count$wasCastFromGraveyard.1.0\n"));
    // The Five Doctors: kicked count, several cards.
    EXPECT_TRUE(supported("SP$ ChangeZone | Origin$ Library | OriginAlternative$ Graveyard | Destination$ Hand | "
                          "DestinationAlternative$ Battlefield | DestAltSVar$ MANDATORY Count$TimesKicked | "
                          "ChangeType$ Doctor | ChangeNum$ 5"));
    // Green Sun's Twilight: an explicit compare.
    EXPECT_TRUE(
        supported("SP$ ChangeZone | Origin$ Library | Destination$ Hand | DestinationAlternative$ Battlefield | "
                  "DestAltSVar$ X | DestAltSVarCompare$ GE5 | ChangeType$ Creature",
                  "SVar:X:Count$xPaid\n"));
}

TEST(T8_131KeyDestaltsvarParam, TargetedReturnFromAGraveyardIsRead)
{
    // T8-442: the zone handler picks the destination of a targeted return while planning.
    EXPECT_FALSE(hasReason("SP$ ChangeZone | ValidTgts$ Creature.YouOwn | Origin$ Graveyard | Destination$ Hand | "
                           "DestinationAlternative$ Battlefield | DestAltSVar$ MANDATORY X | Tapped$ True",
                           "param:ChangeZone.DestAltSVar", "SVar:X:Count$Kicked.1.0\n"));
}

TEST(T8_131KeyDestaltsvarParam, ReturnFromAnotherZoneStaysManual)
{
    EXPECT_TRUE(hasReason("SP$ ChangeZone | ValidTgts$ Creature.YouOwn | Origin$ Exile | Destination$ Hand | "
                          "DestinationAlternative$ Battlefield | DestAltSVar$ MANDATORY X",
                          "param:ChangeZone.DestAltSVar", "SVar:X:Count$Kicked.1.0\n"));
}

TEST(T8_131KeyDestaltsvarParam, UnreadableSVarStaysManual)
{
    // No SVar table: an X can't be worked out.
    EXPECT_TRUE(hasReason("SP$ ChangeZone | Origin$ Library | Destination$ Hand | "
                          "DestinationAlternative$ Battlefield | DestAltSVar$ X | ChangeType$ Creature",
                          "param:ChangeZone.DestAltSVar"));
    // The SVar names nothing on the face.
    EXPECT_TRUE(hasReason("SP$ ChangeZone | Origin$ Library | Destination$ Hand | "
                          "DestinationAlternative$ Battlefield | DestAltSVar$ MANDATORY Bogus | ChangeType$ Creature",
                          "param:ChangeZone.DestAltSVar"));
    // A compare whose operand is another SVar is not measured.
    EXPECT_TRUE(hasReason("SP$ ChangeZone | Origin$ Library | Destination$ Hand | "
                          "DestinationAlternative$ Battlefield | DestAltSVar$ X | DestAltSVarCompare$ GEY | "
                          "ChangeType$ Creature",
                          "param:ChangeZone.DestAltSVarCompare", "SVar:X:Count$xPaid\nSVar:Y:1\n"));
}

TEST(T8_131KeyDestaltsvarParam, AlternativeNeedsTheSVarChoice)
{
    // A second destination with no DestAltSVar and no decider stays manual (Illuna's hand/battlefield pair).
    EXPECT_TRUE(hasReason("SP$ ChangeZone | Origin$ Battlefield | Destination$ Battlefield | "
                          "DestinationAlternative$ Hand | ValidTgts$ Permanent",
                          "param:ChangeZone.AlternativeDecider"));
    // DestAltSVar without a second destination.
    EXPECT_TRUE(hasReason("SP$ ChangeZone | Origin$ Library | Destination$ Hand | DestAltSVar$ X | ChangeType$ Card",
                          "param:ChangeZone.DestAltSVar", "SVar:X:1\n"));
}

TEST(T8_131KeyDestaltsvarParam, DefinedLibraryMoveStaysManual)
{
    // Only a search picks between the two destinations: a Defined$ library card is not one.
    EXPECT_TRUE(hasReason("SP$ ChangeZone | Origin$ Library | Defined$ TopOfLibrary | Destination$ Hand | "
                          "DestinationAlternative$ Battlefield | DestAltSVar$ MANDATORY X",
                          "param:ChangeZone.DestAltSVar", "SVar:X:1\n"));
}
