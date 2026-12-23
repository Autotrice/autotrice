// t8-211: still-manual follow-up for regeneration, cost reduction, play and copy choices.
// This file covers the forms the shared readers now accept. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList linkReasons(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:R\nTypes:Sorcery\nA:SP$ ") +
                         QString::fromLatin1(ability) + QLatin1Char('\n') + QString::fromLatin1(extra);
    return checkAbilityLink(CardScript::parse(text).faces[0].abilities[0]);
}

bool has(const QStringList &reasons, const char *reason)
{
    return reasons.contains(QString::fromLatin1(reason));
}
} // namespace

// CHOICES-PLAYER: the remembered players are stored on the source permanent by an earlier trigger, so the
// ChoosePlayer prompt can read them while the chain expands.
TEST(T8_211_ChoosePlayer, RememberedPlayersCanBeExcluded)
{
    const QStringList reasons =
        linkReasons("ChoosePlayer | Defined$ You | Choices$ Player.Opponent+!IsRemembered | Random$ True");
    EXPECT_FALSE(has(reasons, "valid:ChoosePlayer.Choices.Player.Opponent+!IsRemembered"))
        << reasons.join(',').toStdString();
}

TEST(T8_211_ChoosePlayer, RememberedPlayersCanBeKept)
{
    for (const char *form : {"Player.IsRemembered", "Player.Opponent+IsRemembered", "Player.!IsRemembered"}) {
        const QString ability = QStringLiteral("ChoosePlayer | Defined$ You | Choices$ %1").arg(QLatin1String(form));
        const QStringList reasons = linkReasons(ability.toLatin1().constData());
        EXPECT_FALSE(has(reasons, QStringLiteral("valid:ChoosePlayer.Choices.%1").arg(QLatin1String(form)).toLatin1()))
            << form << ' ' << reasons.join(',').toStdString();
    }
}

// A form the context does not name stays manual.
TEST(T8_211_ChoosePlayer, TargetedChoicesStayManual)
{
    const QStringList reasons = linkReasons("ChoosePlayer | Defined$ You | Choices$ Targeted");
    EXPECT_TRUE(has(reasons, "valid:ChoosePlayer.Choices.Targeted")) << reasons.join(',').toStdString();
}

// COPY-CHOICES: the token copy of a `Choices$` pick joins the combat through the same step as a single-source copy.
TEST(T8_211_CopyPermanent, ChoicesCanJoinTheCombat)
{
    const QStringList reasons = linkReasons(
        "CopyPermanent | Choices$ Creature.nonLegendary | TokenTapped$ True | TokenAttacking$ True | AtEOT$ Sacrifice");
    EXPECT_FALSE(has(reasons, "valid:CopyPermanent.Choices")) << reasons.join(',').toStdString();
    EXPECT_FALSE(has(reasons, "param:CopyPermanent.TokenAttacking")) << reasons.join(',').toStdString();
}

// Another controller still needs its own token set, which the Choices pick does not plan.
TEST(T8_211_CopyPermanent, ChoicesForAnotherControllerStayManual)
{
    const QStringList reasons = linkReasons("CopyPermanent | Choices$ Creature | Controller$ Opponent");
    EXPECT_TRUE(has(reasons, "valid:CopyPermanent.Choices")) << reasons.join(',').toStdString();
}

// REGEN-HOOK: running the sub-ability when the shield is used needs a hook in the resolver's regenerateCard();
// until then the parameter stays a named gap.
TEST(T8_211_Regenerate, RegenerationAbilityStaysManual)
{
    const QStringList reasons = linkReasons(
        "Regenerate | RegenerationAbility$ DBImmediateTrigger",
        "SVar:DBImmediateTrigger:DB$ PutCounter | Defined$ EffectSource | CounterType$ M1M1 | CounterNum$ 1");
    EXPECT_TRUE(has(reasons, "param:Regenerate.RegenerationAbility")) << reasons.join(',').toStdString();
}
