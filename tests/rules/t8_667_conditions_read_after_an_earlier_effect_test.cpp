// t8-667: conditions read after an earlier effect. Scripts are copies of the card shapes.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasons(const char *text)
{
    const FaceSupport s = checkSupport(CardScript::parse(QString::fromLatin1(text)).faces[0]);
    QStringList out = s.vetoReasons;
    for (const AbilitySupport &a : s.abilities) {
        out += a.reasons;
    }
    return out;
}

const char *kJace =
    "Name:T\nManaCost:1 U\nTypes:Legendary Creature Human Wizard\nPT:0/2\n"
    "A:AB$ Draw | Cost$ T | NumCards$ 1 | SubAbility$ DBDiscard\n"
    "SVar:DBDiscard:DB$ Discard | Defined$ You | NumCards$ 1 | Mode$ TgtChoose | SubAbility$ DBExile\n"
    "SVar:DBExile:DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile | RememberChanged$ True | "
    "ConditionCheckSVar$ X | ConditionSVarCompare$ GE5 | SubAbility$ DBReturn\n"
    "SVar:DBReturn:DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | Destination$ Battlefield | Transformed$ "
    "True | ForgetOtherRemembered$ True | SubAbility$ DBCleanup\n"
    "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
    "SVar:X:Count$ValidGraveyard Card.YouOwn\n";

const char *kSoul =
    "Name:T\nManaCost:X W W\nTypes:Enchantment\n"
    "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigSac\n"
    "SVar:TrigSac:DB$ Sacrifice | ConditionPresent$ Card.Self+counters_EQ0_ECHO | SubAbility$ TrigChoose\n"
    "SVar:TrigChoose:DB$ GenericChoice | AILogic$ SoulEcho | ConditionPresent$ Card.Self+counters_GT0_ECHO | "
    "ValidTgts$ Opponent | Choices$ RemoveCounters,DealDamage\n"
    "SVar:DealDamage:DB$ Nothing | Defined$ You\n"
    "SVar:RemoveCounters:DB$ Effect | Duration$ UntilYourNextUpkeep\n";
} // namespace

// A gate on a count the earlier links change (the graveyard after a discard) is re-read when the step runs; the
// links after it that only move what the gated step remembered do nothing when the gate fails.
TEST(T8667ConditionsReadAfterAnEarlierEffect, AGateAfterADrawAndDiscardWithARememberedReturnIsRead)
{
    EXPECT_FALSE(reasons(kJace).contains(QStringLiteral("condition:after-draw")))
        << reasons(kJace).join(' ').toStdString();
}

TEST(T8667ConditionsReadAfterAnEarlierEffect, ATailThatMovesSomethingElseStaysManual)
{
    // The tail moves the source, not what the gated link remembered: skipping the gated link would not stop it.
    QString text = QString::fromLatin1(kJace);
    text.replace(QStringLiteral("Defined$ Remembered | Origin$ Exile"),
                 QStringLiteral("Defined$ Self | Origin$ Exile"));
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    QStringList all;
    for (const AbilitySupport &a : s.abilities) {
        all += a.reasons;
    }
    EXPECT_TRUE(all.contains(QStringLiteral("condition:after-draw"))) << all.join(' ').toStdString();
}

TEST(T8667ConditionsReadAfterAnEarlierEffect, ASacrificeGateOnTheSourceStaysManual)
{
    EXPECT_TRUE(reasons(kSoul).contains(QStringLiteral("condition:after-sacrifice")));
}

// The server shares the exile's verdict with the return only when no other link remembers, before or after it.
TEST(T8667ConditionsReadAfterAnEarlierEffect, AnEarlierLinkThatAlsoRemembersKeepsItManual)
{
    QString text = QString::fromLatin1(kJace);
    text.replace(QStringLiteral("Mode$ TgtChoose"), QStringLiteral("Mode$ TgtChoose | RememberDiscarded$ True"));
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    QStringList all;
    for (const AbilitySupport &a : s.abilities) {
        all += a.reasons;
    }
    EXPECT_TRUE(all.contains(QStringLiteral("condition:after-draw"))) << all.join(' ').toStdString();
}
