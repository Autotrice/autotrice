// t5b-effect-static-combat: Effect-hosted combat statics that need a stored player (Plan 5 long tail). The forms
// are the ones real cards use: `Target$ Player.IsRemembered`, `MustAttack$ ChosenPlayer`, an announced-X cost and
// `AssignNoCombatDamage`. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList effectReasons(const QString &link, const QMap<QString, QString> &svars)
{
    return EffectStaticSpec::parse(ScriptAbility::parse(link), svars).reasons;
}

/// The effect remembers the player it targeted (Call for Aid, Chaos Dragon, Ravener ...).
const QString kRememberTargetedPlayer =
    QStringLiteral("DB$ Effect | ValidTgts$ Player | RememberObjects$ Targeted | StaticAbilities$ S");
} // namespace

// Call for Aid / City Hall / The Second Doctor / Zagorka: the restriction's defender filter names the player the
// effect remembered.
TEST(T5EffectStaticCombatSpec, RememberedPlayerDefenderIsRead)
{
    for (const char *line : {"Mode$ CantAttack | ValidCard$ Creature.YouCtrl | Target$ Player.IsRemembered",
                             "Mode$ CantAttack | ValidCard$ Card.EffectSource | Target$ "
                             "Player.IsRemembered,Planeswalker.RememberedPlayerCtrl",
                             "Mode$ CantAttack | ValidCard$ Creature.YouCtrl | Target$ ChosenPlayer"}) {
        const QStringList reasons = effectReasons(kRememberTargetedPlayer, {{"S", line}});
        EXPECT_TRUE(reasons.isEmpty()) << line << ": " << reasons.join(',').toStdString();
    }
}

// Raving Dead / Knight Rampager / Ruhan / Ursine Monstrosity: the effect is made after a ChoosePlayer link, whose
// pick the static reads as `ChosenPlayer`.
TEST(T5EffectStaticCombatSpec, MustAttackChosenPlayerIsRead)
{
    const QStringList reasons =
        effectReasons(QStringLiteral("DB$ Effect | StaticAbilities$ S"),
                      {{"S", "Mode$ MustAttack | ValidCreature$ Card.EffectSource | MustAttack$ ChosenPlayer"}});
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(',').toStdString();
}

// Ravener (`MustAttack$ Player.IsRemembered`), Dulcet Sirens (`MustAttack$ Remembered`) and Nahiri
// (`MustAttack$ Player`): the defender is a stored player, or any player.
TEST(T5EffectStaticCombatSpec, MustAttackStoredOrAnyPlayerIsRead)
{
    for (const char *line : {"Mode$ MustAttack | ValidCreature$ Card.EffectSource | MustAttack$ Player.IsRemembered",
                             "Mode$ MustAttack | ValidCreature$ Card.EffectSource | MustAttack$ Remembered",
                             "Mode$ MustAttack | MustAttack$ Player | ValidCreature$ Card.EffectSource"}) {
        const QStringList reasons = effectReasons(kRememberTargetedPlayer, {{"S", line}});
        EXPECT_TRUE(reasons.isEmpty()) << line << ": " << reasons.join(',').toStdString();
    }
}

// War Cadence / War Tax: the cost is the number the effect stamped (`SetChosenNumber$ X`, `Count$ChosenNumber`).
TEST(T5EffectStaticCombatSpec, AnnouncedXCostIsRead)
{
    for (const char *line :
         {"Mode$ CantBlockUnless | Cost$ XChosen", "Mode$ CantAttackUnless | ValidCard$ Creature | Cost$ XChosen"}) {
        const QMap<QString, QString> svars{{"S", line}, {"X", "Count$xPaid"}, {"XChosen", "Count$ChosenNumber"}};
        const QStringList reasons =
            effectReasons(QStringLiteral("DB$ Effect | StaticAbilities$ S | SetChosenNumber$ X"), svars);
        EXPECT_TRUE(reasons.isEmpty()) << line << ": " << reasons.join(',').toStdString();
    }
}

// Bone Dancer and the other Laccolith-style cards: this one is already read (`EffectSource`, `IsRemembered`).
TEST(T5EffectStaticCombatSpec, AssignNoCombatDamageIsRead)
{
    EXPECT_TRUE(effectReasons(QStringLiteral("DB$ Effect | StaticAbilities$ S"),
                              {{"S", "Mode$ AssignNoCombatDamage | ValidCard$ Card.EffectSource"}})
                    .isEmpty());
    EXPECT_TRUE(effectReasons(QStringLiteral("DB$ Effect | ValidTgts$ Creature | RememberObjects$ Targeted | "
                                             "StaticAbilities$ S"),
                              {{"S", "Mode$ AssignNoCombatDamage | ValidCard$ Card.IsRemembered"}})
                    .isEmpty());
}

// Mirri, Weatherlight Duelist: an AttackRestrict gated on the source being tapped, and an Effect-hosted
// BlockRestrict scoped to each opponent.
TEST(T5EffectStaticCombatSpec, GatedAttackAndScopedBlockRestrictAreRead)
{
    const QString printed =
        QStringLiteral("Name:Test\nManaCost:1\nTypes:Legendary Creature\n"
                       "S:Mode$ AttackRestrict | IsPresent$ Card.Self+tapped | MaxAttackers$ 1 | ValidDefender$ You\n");
    const FaceSupport support = checkSupport(CardScript::parse(printed).faces[0]);
    EXPECT_TRUE(support.vetoReasons.isEmpty()) << support.vetoReasons.join(',').toStdString();

    const QStringList reasons =
        effectReasons(QStringLiteral("DB$ Effect | StaticAbilities$ S"),
                      {{"S", "Mode$ BlockRestrict | MaxBlockers$ 1 | ValidDefender$ Opponent"}});
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(',').toStdString();
}

// Runed Arch: TargetMin$/TargetMax$ X with X:Count$xPaid is judged with the face's SVars, so the Effect's static
// is not refused as an unreadable expression.
TEST(T5EffectStaticCombatSpec, ComputedTargetBoundsReadPaidX)
{
    const QMap<QString, QString> svars{{"S", "Mode$ CantBlockBy | ValidAttacker$ Card.IsRemembered"},
                                       {"X", "Count$xPaid"}};
    const QStringList reasons =
        effectReasons(QStringLiteral("DB$ Effect | ValidTgts$ Creature.powerLE2 | TargetMin$ X | TargetMax$ X | "
                                     "RememberObjects$ Targeted | ForgetOnMoved$ Battlefield | StaticAbilities$ S"),
                      svars);
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(',').toStdString();
}

// A player word this slice does not read stays manual with a reason.
TEST(T5EffectStaticCombatSpec, UnreadPlayerWordsStayManual)
{
    for (const char *line : {"Mode$ MustAttack | ValidCreature$ Card.Self | MustAttack$ Opponent.lifeEQX"}) {
        EXPECT_FALSE(
            effectReasons(kRememberTargetedPlayer, {{"S", line}, {"X", "Count$OppGreatestLifeTotal"}}).isEmpty())
            << line;
    }
}
