// ZONE-MOVE-OPTIONS follow-up: zone-move and sacrifice options left manual by earlier slices.
// DESTROY-SAC: `Sacrifice | ... | Destroy$ True` destroys the picked permanents instead of sacrificing them
// (discard_sacrifice_arm notes them for Mode$ Destroyed and skips an indestructible pick).
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{

QStringList linkReasons(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:B\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    return checkAbilityLink(CardScript::parse(text).faces[0].abilities[0]);
}

bool has(const QStringList &reasons, const char *reason)
{
    return reasons.contains(QString::fromLatin1(reason));
}

} // namespace

TEST(T8_205_ZoneMoveAndSacrificeOptions, SacrificeDestroyIsRead)
{
    // Imperial Edict: each opponent sacrifices a creature, and the sacrifice is a destruction.
    const QStringList reasons = linkReasons("Sacrifice | ValidTgts$ Opponent | SacValid$ Creature | Destroy$ True");
    EXPECT_FALSE(has(reasons, "param:Sacrifice.Destroy")) << reasons.join(',').toStdString();
}

TEST(T8_205_ZoneMoveAndSacrificeOptions, SacrificeDestroyFalseIsRead)
{
    const QStringList reasons = linkReasons("Sacrifice | ValidTgts$ Opponent | SacValid$ Creature | Destroy$ False");
    EXPECT_FALSE(has(reasons, "param:Sacrifice.Destroy")) << reasons.join(',').toStdString();
}

TEST(T8_205_ZoneMoveAndSacrificeOptions, SacrificeDestroyWithANonBooleanValueStaysManual)
{
    // Only a plain boolean is read; anything else would silently sacrifice instead of destroying.
    const QStringList reasons = linkReasons("Sacrifice | ValidTgts$ Opponent | SacValid$ Creature | Destroy$ Yes");
    EXPECT_TRUE(has(reasons, "param:Sacrifice.Destroy")) << reasons.join(',').toStdString();
}

TEST(T8_205_ZoneMoveAndSacrificeOptions, PlainSacrificeIsUnchanged)
{
    const QStringList reasons = linkReasons("Sacrifice | ValidTgts$ Opponent | SacValid$ Creature");
    EXPECT_FALSE(has(reasons, "param:Sacrifice.Destroy")) << reasons.join(',').toStdString();
    EXPECT_FALSE(has(reasons, "param:Sacrifice.Mode")) << reasons.join(',').toStdString();
}
