// T8-706 (rem-producers part 1): ChangeZone Unimprint$.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/zone_move_spec.h>

using namespace rules;

namespace
{
QStringList linkReasons(const char *line)
{
    const QMap<QString, QString> svars;
    return checkAbilityLink(ScriptAbility::parse(QString::fromLatin1(line)), false, &svars);
}
} // namespace

TEST(T8706RemProducers, UnimprintIsRead)
{
    const ZoneMoveSpec spec = ZoneMoveSpec::parse(ScriptAbility::parse(
        QStringLiteral("DB$ ChangeZone | Origin$ Exile | Destination$ Hand | Defined$ Imprinted | Unimprint$ True")));
    EXPECT_TRUE(spec.unimprint);
    EXPECT_FALSE(spec.unsupported.contains(QStringLiteral("param:ChangeZone.Unimprint")))
        << spec.unsupported.join(',').toStdString();
}

TEST(T8706RemProducers, UnimprintDefaultsOff)
{
    const ZoneMoveSpec spec = ZoneMoveSpec::parse(ScriptAbility::parse(
        QStringLiteral("DB$ ChangeZone | Origin$ Exile | Destination$ Hand | Defined$ Imprinted")));
    EXPECT_FALSE(spec.unimprint);
}

TEST(T8706RemProducers, UnreadableUnimprintStaysManual)
{
    const ZoneMoveSpec spec = ZoneMoveSpec::parse(ScriptAbility::parse(
        QStringLiteral("DB$ ChangeZone | Origin$ Exile | Destination$ Hand | Defined$ Imprinted | Unimprint$ Maybe")));
    EXPECT_FALSE(spec.unsupported.isEmpty());
}

TEST(T8706RemProducers, DuplicantLinkLeavesNoUnimprintReason)
{
    const QStringList reasons =
        linkReasons("DB$ ChangeZone | Unimprint$ True | Imprint$ True | ImprintLast$ True | Origin$ Battlefield | "
                    "Destination$ Exile | ValidTgts$ Creature.!token");
    EXPECT_FALSE(reasons.contains(QStringLiteral("param:ChangeZone.Unimprint"))) << reasons.join(',').toStdString();
}

TEST(T8706RemProducers, UnimprintWithoutImprintStaysManual)
{
    // Distant Memories' shape: the GenericChoice branch can't run in order with the search, so it stays manual.
    const QStringList reasons =
        linkReasons("DB$ ChangeZone | Origin$ Exile | Destination$ Hand | Defined$ Imprinted | Unimprint$ True");
    EXPECT_TRUE(reasons.contains(QStringLiteral("param:ChangeZone.Unimprint"))) << reasons.join(',').toStdString();
}

TEST(T8706RemProducers, InvalidUnimprintValueIsRefused)
{
    const QStringList reasons =
        linkReasons("DB$ ChangeZone | Unimprint$ Maybe | Imprint$ True | ImprintLast$ True | Origin$ Battlefield | "
                    "Destination$ Exile | ValidTgts$ Creature.!token");
    EXPECT_TRUE(reasons.contains(QStringLiteral("param:ChangeZone.Unimprint"))) << reasons.join(',').toStdString();
}
