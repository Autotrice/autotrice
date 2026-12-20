// t5a-repeateach-remembered-values-a: an inner link of a RepeatEach over cards whose Defined/ValidCards/Choices/
// ChangeType read Remembered reads the iteration card (the pass frames it as the remembered one). Made-up scripts.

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
    return s.abilities.size() == 1 ? s.abilities[0].reasons.join(QLatin1Char(',')) : QStringLiteral("count");
}

const char *kRepeatCards = "RepeatEach | RepeatCards$ Creature | RepeatSubAbility$ DBA";
} // namespace

#define CHECK_SUPPORTED(script)                                                                                        \
    EXPECT_TRUE(supported(kRepeatCards, script)) << reasonsOf(kRepeatCards, script).toStdString()

TEST(T5RepeateachRememberedValuesA, DefinedRememberedOnCardLinks)
{
    CHECK_SUPPORTED("SVar:DBA:DB$ Destroy | Defined$ Remembered\n");
    CHECK_SUPPORTED("SVar:DBA:DB$ Untap | Defined$ Remembered\n");
    CHECK_SUPPORTED("SVar:DBA:DB$ Tap | Defined$ Remembered\n");
    CHECK_SUPPORTED("SVar:DBA:DB$ Pump | Defined$ Remembered | NumAtt$ +1 | NumDef$ +1\n");
    CHECK_SUPPORTED("SVar:DBA:DB$ PutCounter | Defined$ Remembered | CounterType$ P1P1 | CounterNum$ 1\n");
}

TEST(T5RepeateachRememberedValuesA, ChangeZoneDefinedRemembered)
{
    CHECK_SUPPORTED("SVar:DBA:DB$ ChangeZone | Defined$ Remembered | Origin$ Battlefield | Destination$ Hand\n");
}

TEST(T5RepeateachRememberedValuesA, ValidCardsAndChangeTypeReadRemembered)
{
    CHECK_SUPPORTED("SVar:DBA:DB$ DamageAll | ValidCards$ Creature.sharesNameWith Remembered | NumDmg$ 1\n");
    CHECK_SUPPORTED("SVar:DBA:DB$ PumpAll | ValidCards$ Creature.sharesNameWith Remembered | NumAtt$ +1\n");
    CHECK_SUPPORTED("SVar:DBA:DB$ SacrificeAll | ValidCards$ Creature.sharesNameWith Remembered\n");
}

TEST(T5RepeateachRememberedValuesA, RememberedSetCopiesStayManual)
{
    // A write that copies the set, and an amount computed from it, are separate features.
    EXPECT_FALSE(supported(kRepeatCards,
                           "SVar:DBA:DB$ Draw | NumCards$ X\nSVar:X:Count$ValidBattlefield Creature.IsRemembered\n"));
}
