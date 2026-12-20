/** @file t5_effect_remember_objects_a_test.cpp
 *  @brief `RememberObjects$` on an Effect is read as a Defined subject (T5A-EFFECT-REMEMBER-OBJECTS-A): every form
 *         the shared reader names is remembered, a form it can't name stays manual with its own reason, and the
 *         player forms keep their own path. Made-up SVars.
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

/// A static reading the remembered cards, so a `RememberObjects$` producer has a reader.
const QMap<QString, QString> kCardStatic{{"STBig", "Mode$ Continuous | Affected$ Card.IsRemembered | AddPower$ 1"}};
/// The player-valued static for `TriggeredPlayer` (a player, not a card).
const QMap<QString, QString> kPlayerStatic{
    {"STCantAttack", "Mode$ CantAttack | ValidCard$ Creature.ControlledBy Remembered"}};

EffectStaticSpec rememberCard(const QString &form)
{
    return parse(QStringLiteral("DB$ Effect | RememberObjects$ %1 | StaticAbilities$ STBig").arg(form), kCardStatic);
}
} // namespace

TEST(EffectRememberObjectsA, TriggeredCardIsRemembered)
{
    const EffectStaticSpec spec = rememberCard(QStringLiteral("TriggeredCard"));
    EXPECT_TRUE(spec.supported()) << spec.reasons.join(",").toStdString();
    EXPECT_TRUE(spec.remembersTriggered);
}

TEST(EffectRememberObjectsA, TriggeredCardLKICopyIsRememberedThroughDefined)
{
    // Not one of the host's own trigger branches: the shared Defined reader names the event card.
    const EffectStaticSpec spec = rememberCard(QStringLiteral("TriggeredCardLKICopy"));
    EXPECT_TRUE(spec.supported()) << spec.reasons.join(",").toStdString();
    EXPECT_FALSE(spec.remembersTriggered);
    EXPECT_EQ(spec.rememberObjects, QStringLiteral("TriggeredCardLKICopy"));
}

TEST(EffectRememberObjectsA, TriggeredAttackerFormsAreRemembered)
{
    const EffectStaticSpec lki = rememberCard(QStringLiteral("TriggeredAttackerLKICopy"));
    EXPECT_TRUE(lki.supported()) << lki.reasons.join(",").toStdString();
    EXPECT_TRUE(lki.remembersTriggeredAttacker);
    // The plain form is the same event object: the reader resolves it, so the host keeps no flag for it.
    const EffectStaticSpec plain = rememberCard(QStringLiteral("TriggeredAttacker"));
    EXPECT_TRUE(plain.supported()) << plain.reasons.join(",").toStdString();
    EXPECT_FALSE(plain.remembersTriggeredAttacker);
}

TEST(EffectRememberObjectsA, AttachedAndEventDefinedFormsAreRemembered)
{
    for (const char *form :
         {"Enchanted", "Equipped", "TriggeredTarget", "TriggeredCards", "ExiledWith", "Sacrificed", "OriginalHost"}) {
        const EffectStaticSpec spec = rememberCard(QString::fromLatin1(form));
        EXPECT_TRUE(spec.supported()) << form << ": " << spec.reasons.join(",").toStdString();
    }
}

TEST(EffectRememberObjectsA, FilteredRememberedAndTargetedFormsAreRemembered)
{
    // The filter is the shared selector's, so the form is read whole rather than as an exact word.
    const EffectStaticSpec remembered = rememberCard(QStringLiteral("Remembered.Creature"));
    EXPECT_TRUE(remembered.supported()) << remembered.reasons.join(",").toStdString();
    const EffectStaticSpec targeted = rememberCard(QStringLiteral("Targeted.Creature"));
    EXPECT_TRUE(targeted.supported()) << targeted.reasons.join(",").toStdString();
}

TEST(EffectRememberObjectsA, CombinedDefinedFormsAreRemembered)
{
    const EffectStaticSpec spec = rememberCard(QStringLiteral("Self & Targeted"));
    EXPECT_TRUE(spec.supported()) << spec.reasons.join(",").toStdString();
}

TEST(EffectRememberObjectsA, ValidSelectorIsStillReadByTheHost)
{
    const EffectStaticSpec spec = rememberCard(QStringLiteral("Valid Creature.YouCtrl"));
    EXPECT_TRUE(spec.supported()) << spec.reasons.join(",").toStdString();
    EXPECT_EQ(spec.rememberValid, QStringLiteral("Creature.YouCtrl"));
}

TEST(EffectRememberObjectsA, TriggeredPlayerKeepsItsPlayerPath)
{
    const EffectStaticSpec spec = parse(
        QStringLiteral("DB$ Effect | RememberObjects$ TriggeredPlayer | StaticAbilities$ STCantAttack"), kPlayerStatic);
    EXPECT_TRUE(spec.supported()) << spec.reasons.join(",").toStdString();
    EXPECT_TRUE(spec.remembersPlayer);
}

TEST(EffectRememberObjectsA, FormsTheReaderCannotNameStayManual)
{
    // RememberedLKI is a host memory form, not a Defined subject; a player form is not one either (only the
    // player path above reads players).
    for (const char *form : {"RememberedLKI", "ImprintedLKI", "TargetedController", "DelayTriggerRemembered",
                             "Player.IsRemembered", "NoSuchForm"}) {
        const EffectStaticSpec spec = rememberCard(QString::fromLatin1(form));
        EXPECT_FALSE(spec.supported()) << form;
        EXPECT_TRUE(spec.reasons.contains(QStringLiteral("param:Effect.RememberObjects.") + QString::fromLatin1(form)))
            << form << ": " << spec.reasons.join(",").toStdString();
    }
}

TEST(EffectRememberObjectsA, FormsOnlyAnotherApiResolvesStayManual)
{
    // The shared reader has a graveyard and a cost-paid record only for the APIs that work in those zones.
    for (const char *form : {"ValidGraveyard Creature.YouOwn", "DiscardedCards"}) {
        const EffectStaticSpec spec = rememberCard(QString::fromLatin1(form));
        EXPECT_FALSE(spec.supported()) << form;
        EXPECT_TRUE(spec.reasons.contains(QStringLiteral("param:Effect.RememberObjects.") + QString::fromLatin1(form)))
            << form << ": " << spec.reasons.join(",").toStdString();
    }
}

TEST(EffectRememberObjectsA, ValidExileFormsAreNotDefinedSubjects)
{
    const EffectStaticSpec spec = rememberCard(QStringLiteral("ValidExile Card.ExiledWithSource+nonLand"));
    EXPECT_FALSE(spec.supported());
    EXPECT_TRUE(
        spec.reasons.contains(QStringLiteral("param:Effect.RememberObjects.ValidExile Card.ExiledWithSource+nonLand")))
        << spec.reasons.join(",").toStdString();
}

TEST(EffectRememberObjectsA, CombinedFormWithAPlayerPartStaysManual)
{
    // The Effect remembers cards or one player, not a card set beside a player: the reader's player part names
    // no cards, so the form stays manual instead of silently dropping it.
    const EffectStaticSpec spec = rememberCard(QStringLiteral("You & Valid Permanent.OppCtrl"));
    EXPECT_FALSE(spec.supported());
    EXPECT_TRUE(spec.reasons.contains(QStringLiteral("param:Effect.RememberObjects.You & Valid Permanent.OppCtrl")))
        << spec.reasons.join(",").toStdString();
}
