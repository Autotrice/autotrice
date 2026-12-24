/** @file t8_660_zone_move_and_copy_selection_options_test.cpp
 *  @brief t8-660: a Clone whose `CloneTarget$` names the framed iteration card (Remembered / Imprinted) of a RepeatEach
 *         pass, beside a `Defined$` card to copy.
 *  @ingroup Tests
 */

#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

using namespace rules;

namespace
{
QStringList reasonsOf(const QString &text)
{
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    QStringList out;
    for (const AbilitySupport &a : s.abilities) {
        out += a.reasons;
    }
    return out;
}

const char *kImprinted =
    "Name:Test Deceiver\nManaCost:6\nTypes:Creature Eldrazi\nPT:8/8\n"
    "T:Mode$ Phase | Phase$ BeginCombat | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ DBReveal | "
    "TriggerDescription$ x\n"
    "SVar:DBReveal:DB$ PeekAndReveal | PeekAmount$ 1 | RevealValid$ Card | RememberRevealed$ True | SubAbility$ "
    "CloneArmy\n"
    "SVar:CloneArmy:DB$ RepeatEach | UseImprinted$ True | RepeatCards$ Creature.YouCtrl+Other | RepeatSubAbility$ "
    "DBCopy | SubAbility$ DBCleanup | ConditionDefined$ Remembered | ConditionPresent$ Creature | ConditionCompare$ "
    "EQ1 | Optional$ True\n"
    "SVar:DBCopy:DB$ Clone | Defined$ Remembered | CloneTarget$ %1 | Duration$ UntilEndOfTurn\n"
    "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n";

const char *kRemembered =
    "Name:Test Rush\nManaCost:2 U\nTypes:Instant\n"
    "A:SP$ ChooseCard | Defined$ You | Amount$ 1 | Choices$ Creature | Mandatory$ True | SubAbility$ Pump4Tgt\n"
    "SVar:Pump4Tgt:DB$ RepeatEach | ValidTgts$ Creature.YouCtrl | TargetMin$ 0 | TargetMax$ MaxTargets | "
    "DefinedCards$ Targeted | RepeatSubAbility$ ShapeTgt\n"
    "SVar:ShapeTgt:DB$ Clone | Defined$ ChosenCard | CloneTarget$ Remembered | Duration$ UntilEndOfTurn\n"
    "SVar:MaxTargets:Count$Valid Creature.YouCtrl\n";
} // namespace

TEST(T8660CloneFramed, ImprintedIterationCardBecomesTheCopy)
{
    const QStringList r = reasonsOf(QString::fromLatin1(kImprinted).arg(QStringLiteral("Imprinted")));
    EXPECT_TRUE(r.isEmpty()) << r.join(", ").toStdString();
}

TEST(T8660CloneFramed, RememberedIterationCardBecomesTheCopy)
{
    const QStringList r = reasonsOf(QString::fromLatin1(kRemembered));
    EXPECT_TRUE(r.isEmpty()) << r.join(", ").toStdString();
}

TEST(T8660CloneFramed, AnUnreadCloneTargetStillStaysManual)
{
    const QStringList r = reasonsOf(QString::fromLatin1(kImprinted).arg(QStringLiteral("Flurble")));
    EXPECT_FALSE(r.isEmpty());
}
