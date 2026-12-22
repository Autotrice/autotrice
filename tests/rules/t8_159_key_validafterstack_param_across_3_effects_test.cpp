// AFTER-STACK: `ValidAfterStack$ Ability.IsTargeting <selector>` on an effect link. The chosen player target must
// also satisfy the selector, read against the caster as of activation. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/target_spec.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const QString &ability, const QString &extra = QString())
{
    const QString text =
        QStringLiteral("Name:Test\nManaCost:B\nTypes:Creature Human Wizard\nA:") + ability + QLatin1Char('\n') + extra;
    const FaceSupport support = checkSupport(CardScript::parse(text).faces[0]);
    return support.abilities.isEmpty() ? QStringList{QStringLiteral("no ability")} : support.abilities[0].reasons;
}

bool hasReason(const QStringList &reasons, const QString &wanted)
{
    for (const QString &reason : reasons) {
        if (reason == wanted || reason.startsWith(wanted + QLatin1Char(':'))) {
            return true;
        }
    }
    return false;
}

void expectSupported(const QString &ability, const QString &extra = QString())
{
    const QStringList reasons = reasonsOf(ability, extra);
    EXPECT_TRUE(reasons.isEmpty()) << ability.toStdString() << ": " << reasons.join(',').toStdString();
}

void expectReason(const QString &ability, const QString &reason, const QString &extra = QString())
{
    const QStringList reasons = reasonsOf(ability, extra);
    EXPECT_TRUE(hasReason(reasons, reason)) << ability.toStdString() << ": " << reasons.join(',').toStdString();
}

const char *kMoreLife = "AB$ DealDamage | Cost$ R | ValidTgts$ Opponent | "
                        "ValidAfterStack$ Ability.IsTargeting Player.hasMoreLife | NumDmg$ 2";
} // namespace

TEST(T8_159_ValidAfterStack, MoreLifeIsReadForEveryEffectThatTargetsAPlayer)
{
    // The one shared target reader judges the key, so the same restriction is read on DealDamage, Draw and TargetOnly.
    expectSupported(QString::fromLatin1(kMoreLife));
    expectSupported(
        QStringLiteral("AB$ Draw | Cost$ U | ValidTgts$ Opponent | "
                       "ValidAfterStack$ Ability.IsTargeting Player.hasMoreLife | Defined$ You | NumCards$ 1"));
    expectSupported(QStringLiteral("AB$ TargetOnly | Cost$ W | ValidTgts$ Opponent | "
                                   "ValidAfterStack$ Ability.IsTargeting Player.hasMoreLife"));
    // `Opponent.hasMoreLife` keeps the opponents-only base.
    expectSupported(QStringLiteral("AB$ DealDamage | Cost$ R | ValidTgts$ Player | "
                                   "ValidAfterStack$ Ability.IsTargeting Opponent.hasMoreLife | NumDmg$ 2"));
}

TEST(T8_159_ValidAfterStack, HandAndGraveyardCountsAreReadWhenTheirAmountIs)
{
    // Keeper of the Mind: at least Y cards in hand, Y = your hand + 2.
    expectSupported(QStringLiteral("AB$ Draw | Cost$ U | ValidTgts$ Opponent | Defined$ You | NumCards$ 1 | "
                                   "ValidAfterStack$ Ability.IsTargeting Player.HasCardsInHand_Card_GEY"),
                    QStringLiteral("SVar:Y:Count$ValidHand Card.YouOwn/Plus.2"));
    // Keeper of the Dead: at most Y creature cards in the graveyard, Y = your creature graveyard - 2.
    expectSupported(QStringLiteral("AB$ TargetOnly | Cost$ B | ValidTgts$ Opponent | "
                                   "ValidAfterStack$ Ability.IsTargeting Player.HasCardsInGraveyard_Creature_LEY"),
                    QStringLiteral("SVar:Y:Count$ValidGraveyard Creature.YouOwn/Minus.2"));
}

TEST(T8_159_ValidAfterStack, OtherPlayerFormsKeepTheirReasonWithoutTheCount)
{
    // No SVar Y: the amount can't be read, so the link stays manual rather than guessing it.
    expectReason(QStringLiteral("AB$ Draw | Cost$ U | ValidTgts$ Opponent | Defined$ You | NumCards$ 1 | "
                                "ValidAfterStack$ Ability.IsTargeting Player.HasCardsInHand_Card_GEY"),
                 QStringLiteral("param:Draw.ValidAfterStack"));
    // A card selector is not a player the picker can filter.
    expectReason(QStringLiteral("AB$ DealDamage | Cost$ R | ValidTgts$ Opponent | NumDmg$ 2 | "
                                "ValidAfterStack$ Ability.IsTargeting Creature"),
                 QStringLiteral("param:DealDamage.ValidAfterStack"));
    // A property the player reader does not know is never widened to every player.
    expectReason(QStringLiteral("AB$ DealDamage | Cost$ R | ValidTgts$ Opponent | NumDmg$ 2 | "
                                "ValidAfterStack$ Ability.IsTargeting Player.NotAProperty"),
                 QStringLiteral("param:DealDamage.ValidAfterStack"));
}

TEST(T8_159_ValidAfterStack, TheMayPlaySpellingIsAnotherMechanism)
{
    // `ValidAfterStack$ Spell.<props>` belongs to a MayPlay Continuous static, not to an effect link.
    expectReason(QStringLiteral("AB$ DealDamage | Cost$ R | ValidTgts$ Opponent | NumDmg$ 2 | "
                                "ValidAfterStack$ Spell.cmcGE4"),
                 QStringLiteral("param:DealDamage.ValidAfterStack"));
}

TEST(T8_159_ValidAfterStack, CountedFormsKeepTheirPlayerBase)
{
    // The picker tests spec.players before counting: `Opponent.` in a counted form never admits the caster.
    const AfterStackTargets opponents =
        AfterStackTargets::parse(QStringLiteral("Ability.IsTargeting Opponent.HasCardsInHand_Card_GE2"));
    EXPECT_TRUE(opponents.isSupported());
    EXPECT_EQ(opponents.spec.players, TargetSpec::OpponentsOnly);
    const AfterStackTargets anyone =
        AfterStackTargets::parse(QStringLiteral("Ability.IsTargeting Player.HasCardsInGraveyard_Creature_LE2"));
    EXPECT_TRUE(anyone.isSupported());
    EXPECT_EQ(anyone.spec.players, TargetSpec::Any);
}

TEST(T8_159_ValidAfterStack, ALinkWithNoPlayerTargetHasNothingToRestrict)
{
    expectReason(QStringLiteral("AB$ DealDamage | Cost$ R | Defined$ Opponent | NumDmg$ 2 | "
                                "ValidAfterStack$ Ability.IsTargeting Player.hasMoreLife"),
                 QStringLiteral("param:DealDamage.ValidAfterStack"));
    // Targeting a card only: the selector names a player, which the link never targets.
    expectReason(QStringLiteral("AB$ DealDamage | Cost$ R | ValidTgts$ Creature | NumDmg$ 2 | "
                                "ValidAfterStack$ Ability.IsTargeting Player.hasMoreLife"),
                 QStringLiteral("param:DealDamage.ValidAfterStack"));
}
