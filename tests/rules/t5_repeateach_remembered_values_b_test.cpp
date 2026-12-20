// t5a-repeateach-remembered-values-b: an inner link of a RepeatEach reads the iteration object through
// Remembered/Imprinted on keys other than Defined/ValidCards/Choices/ChangeType (AttachedTo, EffectOwner, Object...).
// The pass frames the iteration's card as the remembered one, and player-valued keys are rewritten to the
// iteration's player. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
FaceSupport supportOf(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    return checkSupport(CardScript::parse(text).faces[0]);
}

bool supported(const char *ability, const char *extra = "")
{
    const FaceSupport s = supportOf(ability, extra);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}

QString reasonsOf(const char *ability, const char *extra = "")
{
    const FaceSupport s = supportOf(ability, extra);
    if (s.abilities.size() != 1) {
        return QStringLiteral("ability count %1").arg(s.abilities.size());
    }
    return s.abilities[0].reasons.join(QLatin1Char(','));
}

const char *kRepeatCards = "RepeatEach | RepeatCards$ Creature | RepeatSubAbility$ DBA";
const char *kRepeatPlayers = "RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBA";

const char *kTokenAttached = "SVar:DBA:DB$ Token | TokenScript$ role_cursed | AttachedTo$ Remembered\n";
const char *kAttachObject = "SVar:DBA:DB$ Attach | Object$ Remembered | Defined$ Self\n";
const char *kEffectOwner = "SVar:DBA:DB$ Effect | StaticAbilities$ STCant | EffectOwner$ Remembered\n"
                           "SVar:STCant:Mode$ CantBeCast | ValidCard$ Instant | Caster$ You\n";
} // namespace

TEST(T5RepeateachRememberedValuesB, TokenAttachedToRemembered)
{
    EXPECT_TRUE(supported(kRepeatCards, kTokenAttached)) << reasonsOf(kRepeatCards, kTokenAttached).toStdString();
}

TEST(T5RepeateachRememberedValuesB, AttachObjectRemembered)
{
    EXPECT_TRUE(supported(kRepeatCards, kAttachObject)) << reasonsOf(kRepeatCards, kAttachObject).toStdString();
}

TEST(T5RepeateachRememberedValuesB, EffectOwnerRemembered)
{
    EXPECT_TRUE(supported(kRepeatPlayers, kEffectOwner)) << reasonsOf(kRepeatPlayers, kEffectOwner).toStdString();
}

TEST(T5RepeateachRememberedValuesB, ShowCurrentCardRememberedIsTextOnly)
{
    const char *script = "SVar:DBA:DB$ Untap | Defined$ Self | ShowCurrentCard$ Remembered\n";
    EXPECT_TRUE(supported(kRepeatCards, script)) << reasonsOf(kRepeatCards, script).toStdString();
}

TEST(T5RepeateachRememberedValuesB, StackDescriptionRememberedIsTextOnly)
{
    const char *script = "SVar:DBA:DB$ Destroy | Defined$ Self | StackDescription$ destroy Remembered\n";
    EXPECT_TRUE(supported(kRepeatCards, script)) << reasonsOf(kRepeatCards, script).toStdString();
}

TEST(T5RepeateachRememberedValuesB, ChoiceTitleAppendRememberedIsTextOnly)
{
    const char *script = "SVar:DBA:DB$ ChooseCard | Defined$ You | Choices$ Creature | ChoiceTitleAppend$ Remembered\n";
    EXPECT_TRUE(supported(kRepeatCards, script)) << reasonsOf(kRepeatCards, script).toStdString();
}

TEST(T5RepeateachRememberedValuesB, ChangeZoneChooserAlreadyReadsTheIterationPlayer)
{
    // Handled before this slice (J4c): with both the chooser and the zone's player on the iteration, the check's
    // "chooser is the zone's player" holds. A Chooser$ Remembered with no DefinedPlayer stays manual (zone.cpp's
    // chooser check is owned by another slice).
    const char *script =
        "SVar:DBA:DB$ ChangeZone | Origin$ Graveyard | Destination$ Exile | ChangeType$ Card | ChangeNum$ 1 | "
        "Chooser$ Remembered | DefinedPlayer$ Remembered | Mandatory$ True\n";
    EXPECT_TRUE(supported(kRepeatCards, script)) << reasonsOf(kRepeatCards, script).toStdString();
}

TEST(T5RepeateachRememberedValuesB, TokenOwnerAlreadyReadsTheIterationPlayer)
{
    // Handled before this slice: a token owned by the iteration's player.
    const char *script = "SVar:DBA:DB$ Token | TokenScript$ role_cursed | TokenOwner$ Remembered\n";
    EXPECT_TRUE(supported(kRepeatPlayers, script)) << reasonsOf(kRepeatPlayers, script).toStdString();
}

TEST(T5RepeateachRememberedValuesB, ChangeZoneAttachedToRememberedStaysManual)
{
    // The zone move reads AttachedTo$ only for its own fixed host forms; a remembered host has no resolver branch.
    const char *script =
        "SVar:DBA:DB$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ChangeType$ Card | ChangeNum$ 1 | "
        "AttachedTo$ Remembered | Mandatory$ True\n";
    EXPECT_FALSE(supported(kRepeatCards, script));
    EXPECT_TRUE(reasonsOf(kRepeatCards, script).contains(QLatin1String("AttachedTo")))
        << reasonsOf(kRepeatCards, script).toStdString();
}

TEST(T5RepeateachRememberedValuesB, CloneTargetRememberedStaysManual)
{
    // CloneTarget$ has its own subject forms (Targeted, Self, Valid <selector>); a remembered card is not one.
    const char *script = "SVar:DBA:DB$ Clone | CloneTarget$ Remembered | Defined$ You\n";
    EXPECT_FALSE(supported(kRepeatCards, script));
    EXPECT_TRUE(reasonsOf(kRepeatCards, script).contains(QLatin1String("CloneTarget")))
        << reasonsOf(kRepeatCards, script).toStdString();
}
