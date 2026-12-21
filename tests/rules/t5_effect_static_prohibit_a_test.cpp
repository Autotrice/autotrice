/** @file t5_effect_static_prohibit_a_test.cpp
 *  @brief T5b Effect-hosted "can't" statics: CantRegenerate, CantBeActivated, NumLoyaltyAct are read (and CantCrew
 *         stays manual). Made-up SVars.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/effects/effect_static.h>

using namespace rules;

namespace
{
EffectStaticSpec parse(const QString &link, const QMap<QString, QString> &svars)
{
    return EffectStaticSpec::parse(ScriptAbility::parse(link), svars);
}

EffectStaticSpec parseOne(const QString &staticLine, const QString &linkExtra = QString())
{
    return parse(QStringLiteral("DB$ Effect | StaticAbilities$ ST | ") + linkExtra,
                 {{QStringLiteral("ST"), staticLine}});
}

QString joined(const EffectStaticSpec &spec)
{
    return spec.reasons.join(QLatin1Char(','));
}

bool hasPrefix(const QStringList &reasons, const QString &prefix)
{
    for (const QString &reason : reasons) {
        if (reason.startsWith(prefix)) {
            return true;
        }
    }
    return false;
}
} // namespace

TEST(T5EffectStaticProhibitA, CantRegenerateOnARememberedCardIsSupported)
{
    // server_card_effects.cpp cantBeRegenerated reads an Effect's CantRegenerate line.
    const EffectStaticSpec spec = parseOne(QStringLiteral("Mode$ CantRegenerate | ValidCard$ Card.IsRemembered"),
                                           QStringLiteral("RememberObjects$ Targeted"));
    EXPECT_TRUE(spec.supported()) << joined(spec).toStdString();
    // The static reads a remembered set the link never made.
    const EffectStaticSpec unheld = parseOne(QStringLiteral("Mode$ CantRegenerate | ValidCard$ Card.IsRemembered"));
    EXPECT_FALSE(unheld.supported());
    EXPECT_TRUE(unheld.reasons.contains(QStringLiteral("static:remembered"))) << joined(unheld).toStdString();
    // A parameter the printed reader can't take keeps its own reason, not the generic mode one.
    const EffectStaticSpec odd =
        parseOne(QStringLiteral("Mode$ CantRegenerate | ValidCard$ Card.IsRemembered | Bogus$ 1"),
                 QStringLiteral("RememberObjects$ Targeted"));
    EXPECT_FALSE(odd.supported());
    EXPECT_TRUE(hasPrefix(odd.reasons, QStringLiteral("static:CantRegenerate:"))) << joined(odd).toStdString();
    // A gate that reads the Effect's source can't be judged later from the table.
    const EffectStaticSpec gated =
        parseOne(QStringLiteral("Mode$ CantRegenerate | ValidCard$ Card.IsRemembered | IsPresent$ Creature.Self"),
                 QStringLiteral("RememberObjects$ Targeted"));
    EXPECT_FALSE(gated.supported());
    EXPECT_TRUE(gated.reasons.contains(QStringLiteral("static:CantRegenerate:condition")))
        << joined(gated).toStdString();
}

TEST(T5EffectStaticProhibitA, CantBeActivatedIsSupported)
{
    // server_cast_restrictions.cpp activationRefusal reads an Effect's CantBeActivated line.
    const EffectStaticSpec plain = parseOne(
        QStringLiteral("Mode$ CantBeActivated | ValidCard$ Card.IsRemembered | ValidSA$ Activated.!ManaAbility"),
        QStringLiteral("RememberObjects$ Targeted"));
    EXPECT_TRUE(plain.supported()) << joined(plain).toStdString();
    // Activator$ Player.IsRemembered reads the players the link remembered (a targeted player).
    const EffectStaticSpec activator =
        parseOne(QStringLiteral("Mode$ CantBeActivated | ValidCard$ Card | Activator$ Player.IsRemembered"),
                 QStringLiteral("ValidTgts$ Player | RememberObjects$ Targeted"));
    EXPECT_TRUE(activator.supported()) << joined(activator).toStdString();
    const EffectStaticSpec noPlayer =
        parseOne(QStringLiteral("Mode$ CantBeActivated | ValidCard$ Card | Activator$ Player.IsRemembered"));
    EXPECT_FALSE(noPlayer.supported());
    EXPECT_TRUE(noPlayer.reasons.contains(QStringLiteral("static:remembered"))) << joined(noPlayer).toStdString();
    // A spell-only ValidSA$ is a reason of its own.
    const EffectStaticSpec spell = parseOne(QStringLiteral("Mode$ CantBeActivated | ValidCard$ Card | ValidSA$ Spell"));
    EXPECT_FALSE(spell.supported());
    EXPECT_TRUE(spell.reasons.contains(QStringLiteral("static:mode.CantBeActivated"))) << joined(spell).toStdString();
    EXPECT_TRUE(hasPrefix(spell.reasons, QStringLiteral("static:CantBeActivated:"))) << joined(spell).toStdString();
}

TEST(T5EffectStaticProhibitA, CombinedCombatAndActivationLineDropsTheActivationPart)
{
    // The combat part is applied by server_combat_restrictions; the CantBeActivated part by activationRefusal.
    const EffectStaticSpec both =
        parseOne(QStringLiteral("Mode$ CantAttack,CantBlock,CantBeActivated | ValidCard$ Card.IsRemembered"),
                 QStringLiteral("RememberObjects$ Targeted"));
    EXPECT_TRUE(both.supported()) << joined(both).toStdString();
    // CantCrew has no server reader yet: it stays manual.
    const EffectStaticSpec crew =
        parseOne(QStringLiteral("Mode$ CantAttack,CantBlock,CantCrew | ValidCard$ Card.IsRemembered"),
                 QStringLiteral("RememberObjects$ Targeted"));
    EXPECT_FALSE(crew.supported());
    EXPECT_TRUE(crew.reasons.contains(QStringLiteral("static:mode.CantCrew"))) << joined(crew).toStdString();
}

TEST(T5EffectStaticProhibitA, NumLoyaltyActIsSupported)
{
    // server_cast_restrictions.cpp loyaltyActivationLimit reads an Effect's NumLoyaltyAct line.
    const EffectStaticSpec twice =
        parseOne(QStringLiteral("Mode$ NumLoyaltyAct | ValidCard$ Planeswalker.YouCtrl | Twice$ True"));
    EXPECT_TRUE(twice.supported()) << joined(twice).toStdString();
    const EffectStaticSpec extra =
        parseOne(QStringLiteral("Mode$ NumLoyaltyAct | ValidCard$ Planeswalker.YouCtrl | Additional$ 2"));
    EXPECT_TRUE(extra.supported()) << joined(extra).toStdString();
    // Exactly one of Twice$ / Additional$ must be there.
    const EffectStaticSpec neither = parseOne(QStringLiteral("Mode$ NumLoyaltyAct | ValidCard$ Planeswalker.YouCtrl"));
    EXPECT_FALSE(neither.supported());
    EXPECT_TRUE(hasPrefix(neither.reasons, QStringLiteral("static:NumLoyaltyAct:"))) << joined(neither).toStdString();
}
