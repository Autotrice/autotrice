// t8-023-shared-target-keys-targets: the shared target reader judges a link's target shape once for every API.
// The player terms a mass effect may target are the ones the shared picker enforces (whose turn it is, more lands),
// an effect whose handler acts on each arrow may take several targets, and `Defined$ Targeted` beside `ValidTgts$`
// names the same arrow. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsFor(const char *ability, const QString &extra = QString())
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + extra;
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.isEmpty() ? QStringList() : s.abilities[0].reasons;
}

bool supported(const char *ability, const QString &extra = QString())
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + extra;
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}

bool hasReason(const char *ability, const char *reason, const QString &extra = QString())
{
    return reasonsFor(ability, extra).contains(QString::fromLatin1(reason));
}
} // namespace

TEST(T8_023SharedTargetKeysTargetsTest, MassEffectTargetsThePlayersThePickerRestricts)
{
    // server_card_effects playerTargetLegality enforces activeOnly and moreLandsThanYou for every arrowed link, so
    // the shared target reader accepts those player terms on the mass effects too.
    EXPECT_TRUE(supported("DestroyAll | ValidTgts$ Player.Opponent+Active | ValidCards$ Creature"));
    EXPECT_TRUE(supported("DamageAll | ValidTgts$ Player.withMoreLandsThanYou | ValidCards$ Creature | NumDmg$ 1"));
    EXPECT_TRUE(supported("PumpAll | ValidTgts$ Player.Opponent+Active | ValidCards$ Creature | NumAtt$ 1"));
    // A card target is still something else: the mass effect acts on the targeted player's permanents.
    EXPECT_TRUE(hasReason("DestroyAll | ValidTgts$ Creature | ValidCards$ Creature", "targets:DestroyAll"));
}

TEST(T8_023SharedTargetKeysTargetsTest, SeveralTargetsTableMatchesTheHandlers)
{
    // each_damage_handler declares multipleTargets: it plans one damage batch per arrow.
    EXPECT_TRUE(supported("EachDamage | ValidTgts$ Creature | DefinedDamagers$ Valid Creature.YouCtrl | NumDmg$ 1 | "
                          "TargetMax$ 2"));
    // connive_handler does not: a Connive still acts on one target.
    EXPECT_TRUE(hasReason("Connive | ValidTgts$ Creature.YouCtrl | TargetMax$ 2", "targets:many"));
}

TEST(T8_023SharedTargetKeysTargetsTest, EffectKeepsTheParentTargetItImprints)
{
    // effect_static_handler reads ImprintCards$ Targeted from the parent link's target, like RememberObjects$.
    const QString unblockable = QStringLiteral(
        "SVar:Unblockable:Mode$ CantBlockBy | ValidAttacker$ Card.IsImprinted | Description$ x\n");
    const QStringList chainReasons = reasonsFor(
        "TargetOnly | ValidTgts$ Creature | SubAbility$ DBEffect",
        QStringLiteral("SVar:DBEffect:DB$ Effect | ImprintCards$ Targeted | StaticAbilities$ Unblockable\n") +
            unblockable);
    EXPECT_TRUE(chainReasons.isEmpty()) << chainReasons.join(QStringLiteral("|")).toStdString();
    // With no earlier target there is nothing to keep.
    EXPECT_TRUE(hasReason("Effect | ImprintCards$ Targeted | StaticAbilities$ Unblockable", "targets:none",
                          unblockable));
}

TEST(T8_023SharedTargetKeysTargetsTest, EachDamageReadsDefinedTargetedBesideItsArrow)
{
    // Defined$ Targeted names the very card ValidTgts$ chose (each_damage_handler reads ctx.targets).
    EXPECT_TRUE(supported("EachDamage | ValidTgts$ Creature | DefinedDamagers$ Valid Creature.YouCtrl | "
                          "Defined$ Targeted | NumDmg$ 1"));
    // Any other Defined$ beside ValidTgts$ names a second subject the handler would ignore.
    EXPECT_TRUE(hasReason("EachDamage | ValidTgts$ Creature | DefinedDamagers$ Valid Creature.YouCtrl | "
                          "Defined$ Remembered | NumDmg$ 1",
                          "targets:EachDamage.defined"));
}
