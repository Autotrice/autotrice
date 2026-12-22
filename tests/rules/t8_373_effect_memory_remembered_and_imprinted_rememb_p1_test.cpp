// T8-373 (part 1 of 4): Effect memory, Remembered and Imprinted, RememberObjects.
// One `RememberObjects$` value may name several subjects joined by `&`: a card form and/or a player form. The
// player is kept beside the cards (`TargetedPlayer & RememberedCard`, `ThisTargetedCard & ThisTargetedPlayer`), and
// a player named by the offered trigger's record (`TriggeredActivator`) is remembered too. Scripts are made-up
// cards unless a test says it reads the real ones; the reasons are what the coverage dump reports.

#include <QFile>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effects/effect_static.h>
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

/// Every reason the support check reports for the whole chain of a made-up card.
QStringList chainReasons(const QString &ability, const QString &extra = {})
{
    const CardFace face = faceOf(QStringLiteral("A:SP$ ") + ability + QLatin1Char('\n') + extra);
    QStringList all;
    for (const AbilitySupport &a : checkSupport(face).abilities) {
        all.append(a.reasons);
    }
    return all;
}

/// The `RememberObjects$` reasons only: the rest of a spec may be manual for its own keys.
QStringList rememberReasons(const EffectStaticSpec &spec)
{
    QStringList out;
    for (const QString &reason : spec.reasons) {
        if (reason.startsWith(QLatin1String("param:Effect.RememberObjects"))) {
            out.append(reason);
        }
    }
    return out;
}

bool has(const QStringList &reasons, const QString &reason)
{
    return reasons.contains(reason);
}

/// The support reasons of one real card script, read from FORGE_CARDSFOLDER; empty when unset (skipped by caller).
QStringList realCardReasons(const QString &folder, const QString &relative)
{
    QFile file(folder + QLatin1Char('/') + relative);
    if (!file.open(QIODevice::ReadOnly)) {
        return {QStringLiteral("file-not-read")};
    }
    const CardFace face = CardScript::parse(QString::fromUtf8(file.readAll())).faces[0];
    QStringList all;
    for (const AbilitySupport &a : checkSupport(face).abilities) {
        all.append(a.reasons);
    }
    return all;
}
} // namespace

// Call for Aid: the effect remembers the player the parent link targeted and the cards that link remembered.
TEST(T8373EffectMemoryRememberedAndImprintedRemembP1, TargetedPlayerAndRememberedCardSplit)
{
    const EffectStaticSpec spec = effectSpec(
        QStringLiteral("Effect | RememberObjects$ TargetedPlayer & RememberedCard | StaticAbilities$ STCantAttack"),
        QStringLiteral("SVar:STCantAttack:Mode$ CantAttack | ValidCard$ Creature.YouCtrl | "
                       "Target$ Player.IsRemembered | Description$ You can't attack that player this turn.\n"));
    EXPECT_TRUE(rememberReasons(spec).isEmpty()) << spec.reasons.join(",").toStdString();
    // The card half feeds the shared Defined reader; the player half is its own form.
    EXPECT_EQ(spec.rememberObjects, QStringLiteral("RememberedCard"));
    EXPECT_EQ(spec.rememberPlayerForm, QStringLiteral("TargetedPlayer"));
    EXPECT_TRUE(spec.remembersPlayer);
}

// The same value in a chain: no `param:Effect.RememberObjects.` reason for it.
TEST(T8373EffectMemoryRememberedAndImprintedRemembP1, TargetedPlayerAndRememberedCardChain)
{
    const QStringList reasons = chainReasons(
        QStringLiteral("GainControl | ValidTgts$ Opponent | AllValid$ Creature.TargetedPlayerCtrl | "
                       "RememberControlled$ True | SubAbility$ DBEffect"),
        QStringLiteral("SVar:DBEffect:DB$ Effect | RememberObjects$ TargetedPlayer & RememberedCard | "
                       "StaticAbilities$ STCantSac | SubAbility$ DBCleanup\n"
                       "SVar:STCantSac:Mode$ CantSacrifice | ValidCard$ Card.IsRemembered+YouCtrl | "
                       "Description$ You can't sacrifice those creatures this turn.\n"
                       "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"));
    EXPECT_FALSE(has(reasons, QStringLiteral("param:Effect.RememberObjects.TargetedPlayer & RememberedCard")))
        << reasons.join(",").toStdString();
}

// Horn of Plenty: the effect remembers the player who cast the triggering spell, and its Phase trigger draws for
// that player.
TEST(T8373EffectMemoryRememberedAndImprintedRemembP1, TriggeredActivatorRemembered)
{
    const EffectStaticSpec spec = effectSpec(
        QStringLiteral("Effect | Duration$ Permanent | Triggers$ EOTTrig | "
                       "RememberObjects$ TriggeredActivator"),
        QStringLiteral("SVar:EOTTrig:Mode$ Phase | Phase$ End of Turn | TriggerZones$ Command | "
                       "Execute$ TrigDraw | OneOff$ True | TriggerDescription$ Draw a card at the beginning of the "
                       "next end step.\n"
                       "SVar:TrigDraw:DB$ Draw | Defined$ Player.IsRemembered | NumCards$ 1\n"));
    EXPECT_TRUE(spec.reasons.isEmpty()) << spec.reasons.join(",").toStdString();
    EXPECT_TRUE(spec.remembersPlayer);
    EXPECT_EQ(spec.rememberPlayerForm, QStringLiteral("TriggeredActivator"));
    EXPECT_TRUE(spec.rememberObjects.isEmpty()); // a player, not a card
    EXPECT_TRUE(spec.permanent);
}

// The same line through the chain check, from the SpellCast trigger that supplies the activator (the real card's
// shape, with its UnlessCost / UnlessPayer).
TEST(T8373EffectMemoryRememberedAndImprintedRemembP1, TriggeredActivatorChain)
{
    const CardFace face = faceOf(
        QStringLiteral("T:Mode$ SpellCast | ValidCard$ Card | ValidActivatingPlayer$ Player | "
                       "TriggerZones$ Battlefield | Execute$ DelayedTrigEff\n"
                       "SVar:DelayedTrigEff:DB$ Effect | Duration$ Permanent | Triggers$ EOTTrig | "
                       "RememberObjects$ TriggeredActivator | UnlessCost$ 1 | "
                       "UnlessPayer$ TriggeredActivator | UnlessSwitched$ True\n"
                       "SVar:EOTTrig:Mode$ Phase | Phase$ End of Turn | TriggerZones$ Command | "
                       "Execute$ TrigDraw | OneOff$ True | TriggerDescription$ Draw a card at the beginning of the "
                       "next end step.\n"
                       "SVar:TrigDraw:DB$ Draw | Defined$ Player.IsRemembered | NumCards$ 1\n"));
    QStringList reasons;
    for (const AbilitySupport &a : checkSupport(face).abilities) {
        reasons.append(a.reasons);
    }
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(",").toStdString();
}

// Captain's Maneuver: the effect remembers its own card target and the player it targeted.
TEST(T8373EffectMemoryRememberedAndImprintedRemembP1, ThisTargetedCardAndThisTargetedPlayerSplit)
{
    const EffectStaticSpec spec =
        effectSpec(QStringLiteral("Effect | ValidTgts$ Any | RememberObjects$ ThisTargetedCard & ThisTargetedPlayer | "
                                  "StaticAbilities$ STCantAttack"),
                   QStringLiteral("SVar:STCantAttack:Mode$ CantAttack | ValidCard$ Creature.YouCtrl | "
                                  "Target$ Player.IsRemembered | Description$ test\n"));
    EXPECT_TRUE(rememberReasons(spec).isEmpty()) << spec.reasons.join(",").toStdString();
    EXPECT_EQ(spec.rememberObjects, QStringLiteral("Targeted")); // ThisTargetedCard is this link's own target
    EXPECT_EQ(spec.rememberPlayerForm, QStringLiteral("ThisTargetedPlayer"));
    EXPECT_TRUE(spec.remembersPlayer);
}

// Shieldmage Advocate: the parent link's target is the player, this link's target the card.
TEST(T8373EffectMemoryRememberedAndImprintedRemembP1, TargetedPlayerAndThisTargetedCardSplit)
{
    const EffectStaticSpec spec =
        effectSpec(QStringLiteral("Effect | ValidTgts$ Any | RememberObjects$ TargetedPlayer & ThisTargetedCard | "
                                  "StaticAbilities$ STCantAttack"),
                   QStringLiteral("SVar:STCantAttack:Mode$ CantAttack | ValidCard$ Creature.YouCtrl | "
                                  "Target$ Player.IsRemembered | Description$ test\n"));
    EXPECT_TRUE(rememberReasons(spec).isEmpty()) << spec.reasons.join(",").toStdString();
    EXPECT_EQ(spec.rememberObjects, QStringLiteral("Targeted"));
    EXPECT_EQ(spec.rememberPlayerForm, QStringLiteral("TargetedPlayer"));
    EXPECT_TRUE(spec.remembersPlayer);
}

// A part neither reader names keeps the whole value manual, under the value's own reason.
TEST(T8373EffectMemoryRememberedAndImprintedRemembP1, AnUnreadablePartStaysManual)
{
    const EffectStaticSpec spec =
        effectSpec(QStringLiteral("Effect | RememberObjects$ TargetedPlayer & NotARealForm"));
    EXPECT_TRUE(has(spec.reasons, QStringLiteral("param:Effect.RememberObjects.TargetedPlayer & NotARealForm")))
        << spec.reasons.join(",").toStdString();
}

// Two player parts name one remembered set: still manual.
TEST(T8373EffectMemoryRememberedAndImprintedRemembP1, TwoPlayerPartsStayManual)
{
    const EffectStaticSpec spec =
        effectSpec(QStringLiteral("Effect | RememberObjects$ TargetedPlayer & TriggeredActivator"));
    EXPECT_FALSE(rememberReasons(spec).isEmpty());
}

// Agyrem / Lucius the Eternal: `TriggeredCard` outside a SpellCast chain remembers no spell the server carries.
// Still manual (documented in the PR).
TEST(T8373EffectMemoryRememberedAndImprintedRemembP1, TriggeredCardOutsideSpellCastStaysManual)
{
    const QStringList reasons = chainReasons(
        QStringLiteral("ChangeZone | Defined$ Self | Origin$ Battlefield | Destination$ Exile | SubAbility$ DBEffect"),
        QStringLiteral("SVar:DBEffect:DB$ Effect | RememberObjects$ TriggeredCard | Duration$ Permanent\n"));
    EXPECT_TRUE(has(reasons, QStringLiteral("param:Effect.RememberObjects.TriggeredCard")))
        << reasons.join(",").toStdString();
}

// The real scripts of the two cards this part is about, when the Forge card folder is available.
TEST(T8373EffectMemoryRememberedAndImprintedRemembP1, RealCardsLeaveTheDump)
{
    const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
    if (folder.isEmpty()) {
        GTEST_SKIP() << "set FORGE_CARDSFOLDER to read real scripts";
    }
    const QStringList callForAid = realCardReasons(folder, QStringLiteral("c/call_for_aid.txt"));
    EXPECT_FALSE(has(callForAid, QStringLiteral("param:Effect.RememberObjects.TargetedPlayer & RememberedCard")))
        << callForAid.join(",").toStdString();
    const QStringList hornOfPlenty = realCardReasons(folder, QStringLiteral("h/horn_of_plenty.txt"));
    EXPECT_FALSE(has(hornOfPlenty, QStringLiteral("param:Effect.RememberObjects.TriggeredActivator")))
        << hornOfPlenty.join(",").toStdString();
    EXPECT_TRUE(hornOfPlenty.isEmpty()) << hornOfPlenty.join(",").toStdString();
}
