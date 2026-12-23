// t8-197: player filters. A CopyPermanent whose ValidTgts$ names a player and whose Defined$ names that player's
// cards (`Valid ...TargetedPlayerCtrl`) is read as a player target, not as a card selector. Scripts are made-up
// cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
const char *kCreature = "Name:Player Filter Test\nManaCost:1\nTypes:Creature Human\nPT:1/1\n";

bool supported(const char *ability, const char *extra = "")
{
    const QString text = QString::fromLatin1(kCreature) + QStringLiteral("A:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}

QStringList faceReasons(const QString &script)
{
    const FaceSupport s = checkSupport(CardScript::parse(script).faces[0]);
    QStringList out;
    for (const AbilitySupport &a : s.abilities) {
        out.append(a.reasons);
    }
    out.removeDuplicates();
    return out;
}
} // namespace

// Clone Legion: `ValidTgts$ Player | Defined$ Valid Creature.TargetedPlayerCtrl`. The target is a player, so the
// ValidTgts$ must not be handed to the card selector (`valid:Player`).
TEST(T8_197PlayerFilters, CopyPermanentPlayerTargetIsSupported)
{
    EXPECT_TRUE(supported("CopyPermanent | ValidTgts$ Player | Defined$ Valid Creature.TargetedPlayerCtrl"));
    EXPECT_TRUE(
        supported("CopyPermanent | ValidTgts$ Player | Defined$ Valid Creature.TargetedPlayerCtrl | TargetMin$ 1"));
    // The player words TargetSpec reads.
    EXPECT_TRUE(supported("CopyPermanent | ValidTgts$ Opponent | Defined$ Valid Creature.TargetedPlayerCtrl"));
    EXPECT_TRUE(supported("CopyPermanent | ValidTgts$ Player.Opponent | Defined$ Valid Creature.TargetedPlayerCtrl"));
}

// A player target alone does not make the link readable: the copy still has to name something, and a card-shaped
// Defined$ with a player arrow stays manual.
TEST(T8_197PlayerFilters, CopyPermanentPlayerTargetNeedsTargetedPlayerSelector)
{
    const QStringList reasons =
        faceReasons(QString::fromLatin1(kCreature) +
                    "A:SP$ CopyPermanent | ValidTgts$ Player | Defined$ Self\n");
    EXPECT_TRUE(reasons.contains(QStringLiteral("valid:Player"))) << reasons.join(",").toStdString();
}

// Controller$ TargetedPlayer already reads ValidTgts$ as a player; that form must keep working.
TEST(T8_197PlayerFilters, ControllerTargetedPlayerIsSupported)
{
    EXPECT_TRUE(supported("CopyPermanent | ValidTgts$ Player | Defined$ Self | Controller$ TargetedPlayer"));
}

// Still manual: a PutCounter aimed at a player (Animation Module), and the player-affecting keyword statics
// (Aven Mindcensor's LimitSearchLibrary, K'rrik's pay-life-for-mana). The engine pieces for those are not in this
// slice.
TEST(T8_197PlayerFilters, PutCounterOnPlayerStaysManual)
{
    const QStringList reasons =
        faceReasons(QString::fromLatin1(kCreature) +
                    "A:AB$ PutCounter | Cost$ 1 | ValidTgts$ Player | CounterType$ P1P1 | CounterNum$ 1\n");
    EXPECT_TRUE(reasons.contains(QStringLiteral("valid:Player"))) << reasons.join(",").toStdString();
}
