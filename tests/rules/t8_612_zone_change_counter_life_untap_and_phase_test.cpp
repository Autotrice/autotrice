// t8-612: `Event$ RemoveCounter` stun-counter protection (Fear of Sleep Paralysis) on made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
FaceSupport supportOf(const char *replacement)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Bear\nPT:1/1\n") +
                         QString::fromLatin1(replacement) + QLatin1Char('\n');
    return checkSupport(CardScript::parse(text).faces[0]);
}

ReplacementSpec specOf(const char *replacement)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Bear\nPT:1/1\n") +
                         QString::fromLatin1(replacement) + QLatin1Char('\n');
    const CardScript script = CardScript::parse(text);
    return ReplacementSpec::parse(script.faces[0], script.faces[0].replacements[0]);
}
} // namespace

TEST(T8_612StunRemoval, StunCountersOnOpponentPermanentsLineIsSupported)
{
    const char *line = "R:Event$ RemoveCounter | ActiveZones$ Battlefield | ValidCard$ Permanent.OppCtrl | "
                       "ValidCounterType$ STUN | Layer$ CantHappen | Description$ x";
    EXPECT_EQ(specOf(line).kind, ReplacementSpec::StunRemovalPrevention);
    EXPECT_FALSE(supportOf(line).vetoed);
}

TEST(T8_612StunRemoval, OtherCounterTypesAndShapesStayManual)
{
    EXPECT_TRUE(supportOf("R:Event$ RemoveCounter | ActiveZones$ Battlefield | ValidCard$ Permanent.OppCtrl | "
                          "ValidCounterType$ P1P1 | Layer$ CantHappen | Description$ x")
                    .vetoed);
    EXPECT_TRUE(supportOf("R:Event$ RemoveCounter | ActiveZones$ Graveyard | ValidCard$ Permanent.OppCtrl | "
                          "ValidCounterType$ STUN | Layer$ CantHappen | Description$ x")
                    .vetoed);
}

namespace
{
const char *const kSinkBody =
    "SVar:X:Event$ Moved | ValidLKI$ Card.IsRemembered | Origin$ Stack | Destination$ Graveyard | "
    "ReplaceWith$ MoveLibrary\n"
    "SVar:MoveLibrary:DB$ ChangeZone | Defined$ ReplacedCard | Origin$ Stack | Destination$ Library | "
    "LibraryPosition$ -1 | SubAbility$ ExileSelf\n"
    "SVar:ExileSelf:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile";

QStringList sinkReasons(const QString &effectParams)
{
    const QString ability = QStringLiteral("A:SP$ Effect | ValidTgts$ Card | TgtZone$ Stack | RememberObjects$ "
                                           "Targeted | ") +
                            effectParams + QLatin1Char('\n') + QString::fromLatin1(kSinkBody);
    // An instant: a creature face never reads a spell ability.
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Instant\n") + ability + QLatin1Char('\n');
    const FaceSupport face = checkSupport(CardScript::parse(text).faces[0]);
    return face.abilities.size() == 1 ? face.abilities[0].reasons : QStringList{QStringLiteral("no ability")};
}
} // namespace

TEST(T8_612OnceOnlyMove, AnEffectThatOnlySinksItsRememberedSpellIsSupported)
{
    EXPECT_EQ(sinkReasons(QStringLiteral("ReplacementEffects$ X")), QStringList());
}

TEST(T8_612OnceOnlyMove, TheSelfExileTailStaysManualWhenTheEffectHoldsMoreOrAPermanentHoldsTheLine)
{
    EXPECT_TRUE(sinkReasons(QStringLiteral("ReplacementEffects$ X | StaticAbilities$ Other\n"
                                           "SVar:Other:Mode$ CantBlockBy | ValidAttacker$ Creature"))
                    .contains(QStringLiteral("replacement:once-only-move")));
    const QByteArray own = QByteArray(kSinkBody).replace("SVar:X:", "R:");
    EXPECT_TRUE(supportOf(own.constData()).vetoed);
}
