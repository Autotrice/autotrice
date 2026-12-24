// T8-331 (part 2 of 3): Effect memory, Remembered and Imprinted, RememberObjects.
// The player-valued RememberObjects$ forms (You, TargetedController, Player.IsRemembered, ChosenPlayer,
// ChosenCardController), a mixed card+player set, the TargetedSource spelling for a targeted spell, the
// ImmediateTrigger carried-object reads and TargetOnly's remembered players. Scripts are made-up cards; the
// reasons are what the coverage dump reports.

#include <QMap>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/player_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
CardFace faceOf(const QString &text)
{
    return CardScript::parse(QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature\n") + text).faces[0];
}

EffectStaticSpec effectSpec(const QString &line, const QString &extra = {})
{
    const CardFace face = faceOf(QStringLiteral("A:AB$ ") + line + QLatin1Char('\n') + extra);
    return EffectStaticSpec::parse(face.abilities[0], face.svars);
}

QStringList immediateReasons(const char *remember, const QMap<QString, QString> &svars)
{
    const QByteArray line = QByteArray("DB$ ImmediateTrigger | Execute$ Go | RememberObjects$ ") + remember;
    return checkAbilityLink(ScriptAbility::parse(QString::fromLatin1(line)), false, &svars);
}

QStringList targetOnlyReasons(const QString &line, const QString &extra = {})
{
    const CardFace face = faceOf(QStringLiteral("A:AB$ TargetOnly | ") + line + QLatin1Char('\n') + extra);
    const FaceSupport support = checkSupport(face);
    return support.abilities.isEmpty() ? QStringList{} : support.abilities[0].reasons;
}
} // namespace

TEST(T8331EffectMemoryRememberedAndImprintedRemembP2, EffectRememberObjectsYouRemembersTheController)
{
    // "You can't attack remembered player": RememberObjects$ You carries the effect's controller as a player.
    const EffectStaticSpec spec = effectSpec(QStringLiteral("Effect | RememberObjects$ You | StaticAbilities$ ST"),
                                             QStringLiteral("SVar:ST:Mode$ CantAttack | ValidCard$ Creature.YouCtrl | "
                                                            "Target$ Player.IsRemembered\n"));
    EXPECT_FALSE(spec.reasons.contains(QStringLiteral("param:Effect.RememberObjects.You")))
        << spec.reasons.join(",").toStdString();
    EXPECT_TRUE(spec.remembersPlayer);
}

TEST(T8331EffectMemoryRememberedAndImprintedRemembP2,
     EffectRememberObjectsTargetedControllerRemembersTheTargetsController)
{
    // Render Silent: the targeted spell's controller can't cast spells this turn.
    const EffectStaticSpec spec =
        effectSpec(QStringLiteral("Effect | ValidTgts$ Card | TgtZone$ Stack | RememberObjects$ TargetedController | "
                                  "StaticAbilities$ ST"),
                   QStringLiteral("SVar:ST:Mode$ CantBeCast | ValidCard$ Card | Caster$ Player.IsRemembered | "
                                  "Description$ Its controller can't cast spells.\n"));
    EXPECT_FALSE(spec.reasons.contains(QStringLiteral("param:Effect.RememberObjects.TargetedController")))
        << spec.reasons.join(",").toStdString();
    EXPECT_TRUE(spec.remembersPlayer);
}

TEST(T8331EffectMemoryRememberedAndImprintedRemembP2, EffectRememberObjectsPlayerIsRememberedCarriesTheChainsPlayers)
{
    // Screaming Nemesis: after a damage link remembered the damaged player, the effect carries that player.
    const EffectStaticSpec spec =
        effectSpec(QStringLiteral("Effect | RememberObjects$ Player.IsRemembered | StaticAbilities$ ST"),
                   QStringLiteral("SVar:ST:Mode$ CantAttack | ValidCard$ Creature | "
                                  "Target$ Player.IsRemembered\n"));
    EXPECT_FALSE(spec.reasons.contains(QStringLiteral("param:Effect.RememberObjects.Player.IsRemembered")))
        << spec.reasons.join(",").toStdString();
    EXPECT_TRUE(spec.remembersPlayer);
}

TEST(T8331EffectMemoryRememberedAndImprintedRemembP2, EffectRememberObjectsChosenPlayerAndTargetedKeepsBothSets)
{
    // The Black Gate: the chosen player and the targeted creature are both remembered; the card set is watched.
    const EffectStaticSpec spec =
        effectSpec(QStringLiteral("Effect | ValidTgts$ Creature | RememberObjects$ ChosenPlayer & Targeted | "
                                  "ExileOnMoved$ Battlefield | StaticAbilities$ ST"),
                   QStringLiteral("SVar:ST:Mode$ CantBlockBy | ValidAttacker$ Creature.IsRemembered | "
                                  "ValidBlocker$ Creature.RememberedPlayerCtrl\n"));
    EXPECT_FALSE(spec.reasons.contains(QStringLiteral("param:Effect.RememberObjects.ChosenPlayer & Targeted")))
        << spec.reasons.join(",").toStdString();
    EXPECT_TRUE(spec.remembersPlayer);
}

TEST(T8331EffectMemoryRememberedAndImprintedRemembP2, EffectRememberObjectsChosenCardControllerStaysManual)
{
    // Orzhov Advokist: the controller of the card an earlier ChooseCard picked. The word is a known player form
    // now, so the remembered set is marked as holding a player, but the form stays manual: effect_static's own
    // table (effectRememberPlayerForm) doesn't name it from the effect's context yet.
    const EffectStaticSpec spec =
        effectSpec(QStringLiteral("Effect | RememberObjects$ ChosenCardController | StaticAbilities$ ST"),
                   QStringLiteral("SVar:ST:Mode$ CantAttack | ValidCard$ Creature.RememberedPlayerCtrl | "
                                  "Target$ You | Description$ That player's creatures can't attack.\n"));
    EXPECT_TRUE(spec.reasons.contains(QStringLiteral("param:Effect.RememberObjects.ChosenCardController")))
        << spec.reasons.join(",").toStdString();
    EXPECT_TRUE(spec.remembersPlayer);
}

TEST(T8331EffectMemoryRememberedAndImprintedRemembP2, EffectRememberObjectsTargetedSourceIsTheTargetedSpell)
{
    // Hallow: the targeted stack spell is its own source, so the form reads the targeted card.
    const EffectStaticSpec spec =
        effectSpec(QStringLiteral("Effect | ValidTgts$ Card | TgtZone$ Stack | RememberObjects$ TargetedSource | "
                                  "StaticAbilities$ ST"),
                   QStringLiteral("SVar:ST:Mode$ Continuous | Affected$ Card.IsRemembered | AffectedZone$ Stack | "
                                  "AddKeyword$ Prevent all damage that would be dealt by CARDNAME.\n"));
    EXPECT_FALSE(spec.reasons.contains(QStringLiteral("param:Effect.RememberObjects.TargetedSource")))
        << spec.reasons.join(",").toStdString();
    EXPECT_EQ(spec.rememberObjects, QStringLiteral("Targeted"));
}

TEST(T8331EffectMemoryRememberedAndImprintedRemembP2, EffectRememberObjectsUnreadFormStaysManual)
{
    const EffectStaticSpec spec =
        effectSpec(QStringLiteral("Effect | RememberObjects$ ExiledCards.Other | StaticAbilities$ ST"),
                   QStringLiteral("SVar:ST:Mode$ Continuous | Affected$ Card.IsRemembered | AffectedZone$ Exile\n"));
    EXPECT_TRUE(spec.reasons.contains(QStringLiteral("param:Effect.RememberObjects.ExiledCards.Other")))
        << spec.reasons.join(",").toStdString();
}

TEST(T8331EffectMemoryRememberedAndImprintedRemembP2, ImmediateTriggerCarriesRememberedCardForCardTypeCounts)
{
    // Mount Velus Manticore: X is the number of card types among the carried cards.
    const QMap<QString, QString> svars{
        {QStringLiteral("Go"), QStringLiteral("DB$ DealDamage | ValidTgts$ Any | NumDmg$ X")},
        {QStringLiteral("X"), QStringLiteral("TriggerRemembered$CardTypes")}};
    const QStringList reasons = immediateReasons("RememberedCard", svars);
    EXPECT_FALSE(reasons.contains(QStringLiteral("param:ImmediateTrigger.RememberObjects")))
        << reasons.join(",").toStdString();
}

TEST(T8331EffectMemoryRememberedAndImprintedRemembP2, ImmediateTriggerCarriesRememberedCardForSelectorCounts)
{
    // Seasoned Cryomancer: X counts the carried nonland cards.
    const QMap<QString, QString> svars{
        {QStringLiteral("Go"), QStringLiteral("DB$ Tap | ValidTgts$ Creature | TargetMin$ 0 | TargetMax$ X")},
        {QStringLiteral("X"), QStringLiteral("TriggerRemembered$Valid Card.nonLand")}};
    const QStringList reasons = immediateReasons("RememberedCard", svars);
    EXPECT_FALSE(reasons.contains(QStringLiteral("param:ImmediateTrigger.RememberObjects")))
        << reasons.join(",").toStdString();
}

TEST(T8331EffectMemoryRememberedAndImprintedRemembP2, ImmediateTriggerCarriesTriggeredPlayerForDelayedSelector)
{
    // Kitt Kanto: the reflexive target is a creature the triggering player controls.
    const QMap<QString, QString> svars{
        {QStringLiteral("Go"),
         QStringLiteral("DB$ Pump | ValidTgts$ Creature.ControlledBy DelayTriggerRemembered | NumAtt$ +2")}};
    EXPECT_FALSE(
        immediateReasons("TriggeredPlayer", svars).contains(QStringLiteral("param:ImmediateTrigger.RememberObjects")));
}

TEST(T8331EffectMemoryRememberedAndImprintedRemembP2, ImmediateTriggerCarriesChosenPlayerForDelayedSelector)
{
    // Strax: the reflexive fight target is a creature the chosen player controls.
    const QMap<QString, QString> svars{
        {QStringLiteral("Go"),
         QStringLiteral("DB$ Fight | Defined$ Self | ValidTgts$ Creature.Other+ControlledBy DelayTriggerRemembered")}};
    EXPECT_FALSE(
        immediateReasons("ChosenPlayer", svars).contains(QStringLiteral("param:ImmediateTrigger.RememberObjects")));
}

TEST(T8331EffectMemoryRememberedAndImprintedRemembP2, ImmediateTriggerCarriesRememberedForGreatestManaCost)
{
    // Ill-Timed Explosion reads the highest mana value among the carried cards.
    const QMap<QString, QString> svars{{QStringLiteral("Go"), QStringLiteral("DB$ DamageAll | NumDmg$ X")},
                                       {QStringLiteral("X"), QStringLiteral("TriggerRemembered$GreatestCardManaCost")}};
    const QStringList reasons = immediateReasons("Remembered", svars);
    EXPECT_FALSE(reasons.contains(QStringLiteral("param:ImmediateTrigger.RememberObjects")))
        << reasons.join(",").toStdString();
}

TEST(T8331EffectMemoryRememberedAndImprintedRemembP2, TargetOnlyRemembersAPlayerTarget)
{
    // Orcish Squatters Avatar: the targeted player is remembered so a later count can read RememberedPlayerCtrl.
    const QStringList reasons = targetOnlyReasons(QStringLiteral("ValidTgts$ Player | RememberObjects$ Targeted"),
                                                  QStringLiteral("SVar:X:Count$Valid Land.RememberedPlayerCtrl\n"));
    EXPECT_FALSE(reasons.contains(QStringLiteral("param:TargetOnly.RememberObjects")))
        << reasons.join(",").toStdString();
}

TEST(T8331EffectMemoryRememberedAndImprintedRemembP2, TargetOnlyRemembersTheTargetsController)
{
    // Bronze Tablet / Rules of Acquisition: RememberObjects$ TargetedController remembers whose zone the target is in.
    const QStringList reasons =
        targetOnlyReasons(QStringLiteral("ValidTgts$ Permanent | RememberObjects$ TargetedController"));
    EXPECT_FALSE(reasons.contains(QStringLiteral("param:TargetOnly.RememberObjects")))
        << reasons.join(",").toStdString();
}

TEST(T8331EffectMemoryRememberedAndImprintedRemembP2, TargetOnlyStillRefusesOtherRememberObjects)
{
    const QStringList reasons =
        targetOnlyReasons(QStringLiteral("ValidTgts$ Permanent | RememberObjects$ TriggeredPlayer"));
    EXPECT_TRUE(reasons.contains(QStringLiteral("param:TargetOnly.RememberObjects")))
        << reasons.join(",").toStdString();
}
