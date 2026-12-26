// T5b small prohibition statics: the life locks (CantPayLife), the beamed-up prohibition (nothing in the engine beams
// a permanent up), and CantTarget's stack forms (a spell that can't target something as it is cast). Scripts are
// made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/cant_target.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/life_static.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
FaceSupport supportOf(const char *lines)
{
    const QString text =
        QStringLiteral("Name:Test\nManaCost:1\nTypes:Enchantment\n") + QString::fromLatin1(lines) + QLatin1Char('\n');
    return checkSupport(CardScript::parse(text).faces[0]);
}

QStringList reasonsOf(const char *lines)
{
    return supportOf(lines).vetoReasons;
}
} // namespace

TEST(T5StaticCantMisc, CantPayLifeIsALifeLockTheServerCanRead)
{
    const LifeStatic spec = LifeStatic::parse(ScriptAbility::parse(
        QStringLiteral("Mode$ CantPayLife | ValidPlayer$ Player | ValidCause$ Spell,Activated | ForCost$ True")));
    ASSERT_TRUE(spec.present);
    EXPECT_TRUE(spec.stopsPay);
    EXPECT_FALSE(spec.stopsGain);
    EXPECT_FALSE(spec.stopsLoss);
    EXPECT_EQ(spec.players, LifeStatic::Everyone);
    EXPECT_TRUE(spec.supported()) << spec.reasons.join(',').toStdString();

    const LifeStatic mine = LifeStatic::parse(
        ScriptAbility::parse(QStringLiteral("Mode$ CantPayLife | ValidPlayer$ You | ValidCause$ Activated | "
                                            "ForCost$ True")));
    ASSERT_TRUE(mine.supported()) << mine.reasons.join(',').toStdString();
    EXPECT_EQ(mine.players, LifeStatic::You);
}

TEST(T5StaticCantMisc, CantPayLifeNoLongerVetoesItsFace)
{
    const FaceSupport s = supportOf("S:Mode$ CantPayLife | ValidPlayer$ Player | ValidCause$ Spell,Activated | "
                                    "ForCost$ True | Description$ x");
    EXPECT_TRUE(s.vetoReasons.isEmpty()) << s.vetoReasons.join(',').toStdString();
    EXPECT_FALSE(s.vetoed);
}

TEST(T5StaticCantMisc, CantPayLifeKeepsWhatTheServerCannotJudgeManual)
{
    // The server only refuses life payments on cost paths it prices; a cause or a cost flag it cannot tell stays
    // manual.
    for (const char *line : {"Mode$ CantPayLife | ValidPlayer$ Player | ValidCause$ Triggered | ForCost$ True",
                             "Mode$ CantPayLife | ValidPlayer$ Player | ValidCause$ Spell | ForCost$ False",
                             "Mode$ CantPayLife | ValidPlayer$ Player | ValidCause$ Spell | Bogus$ True"}) {
        EXPECT_FALSE(LifeStatic::parse(ScriptAbility::parse(QString::fromLatin1(line))).supported()) << line;
    }
    // Only an Effect remembers players: the same line printed on a card stays manual.
    EXPECT_TRUE(
        supportOf("S:Mode$ CantPayLife | ValidPlayer$ Player.IsRemembered | ValidCause$ Spell | ForCost$ True").vetoed);
}

TEST(T5StaticCantMisc, CantBeBeamedUpHasNothingToProhibit)
{
    // The engine has no beam-up action at all, so the prohibition already holds: the line is read, not ignored.
    const FaceSupport s = supportOf("S:Mode$ CantBeBeamedUp | ValidCard$ Permanent.EnchantedBy | Secondary$ True");
    EXPECT_TRUE(s.vetoReasons.isEmpty()) << s.vetoReasons.join(',').toStdString();
    EXPECT_FALSE(s.vetoed);
}

TEST(T5StaticCantMisc, CantBeBeamedUpKeepsUnreadableShapesManual)
{
    EXPECT_FALSE(reasonsOf("S:Mode$ CantBeBeamedUp | ValidCard$ Bogus$ | Secondary$ True").isEmpty());
    EXPECT_FALSE(reasonsOf("S:Mode$ CantBeBeamedUp | ValidCard$ Card.Self | Bogus$ True").isEmpty());
}

TEST(T5StaticCantMisc, CantTargetReadsASpellRestrictingItsOwnCast)
{
    // Dream Leash: "you can't choose an untapped permanent as this spell's target as you cast it".
    const CantTargetStatic spec = CantTargetStatic::parse(ScriptAbility::parse(
        QStringLiteral("Mode$ CantTarget | ValidTarget$ Permanent.untapped | EffectZone$ Stack | ValidSource$ "
                       "Spell.Self")));
    ASSERT_TRUE(spec.present);
    EXPECT_TRUE(spec.isSupported()) << spec.reasons.join(',').toStdString();
    EXPECT_TRUE(spec.fromStack);
    EXPECT_TRUE(spec.sourceIsSpell);
    EXPECT_TRUE(spec.hasSource);
    EXPECT_TRUE(spec.hasCard);
}

TEST(T5StaticCantMisc, CantTargetStackFormNoLongerVetoesItsFace)
{
    const FaceSupport s = supportOf("S:Mode$ CantTarget | ValidTarget$ Permanent.untapped | EffectZone$ Stack | "
                                    "ValidSource$ Spell.Self | Description$ x");
    EXPECT_TRUE(s.vetoReasons.isEmpty()) << s.vetoReasons.join(',').toStdString();
    EXPECT_FALSE(s.vetoed);
}

TEST(T5StaticCantMisc, CantTargetKeepsWhatItCannotReadManual)
{
    // A zone it does not know, and a parameter with no reader.
    EXPECT_FALSE(CantTargetStatic::parse(ScriptAbility::parse(QStringLiteral(
                                             "Mode$ CantTarget | ValidTarget$ Creature | EffectZone$ Command")))
                     .isSupported());
    EXPECT_FALSE(CantTargetStatic::parse(
                     ScriptAbility::parse(QStringLiteral("Mode$ CantTarget | ValidTarget$ Creature | Bogus$ True")))
                     .isSupported());
}

TEST(T5StaticCantMisc, FormsAtOtherSeamsKeepTheirExactReasons)
{
    // Deferred on purpose (see the PR): each needs a reader at another seam - the attach spec, the cast-restriction
    // slice, and command-zone statics - so the reason stays exact and the coverage report keeps naming what is
    // missing rather than the form being silently counted as automated.
    const QStringList attach = reasonsOf("S:Mode$ CantAttach | ValidCardToTarget$ Aura.!Attached | "
                                         "Target$ Artifact.nonCreature+YouCtrl | IsPresent$ Card.Self+untapped | "
                                         "Description$ x");
    EXPECT_TRUE(attach.contains(QStringLiteral("static:CantAttach:param:CantAttach.ValidCardToTarget")))
        << attach.join(',').toStdString();

    const QStringList activate = reasonsOf("S:Mode$ CantBeActivated | Activator$ Player.EnchantedController | "
                                           "ValidSA$ Activated.!ManaAbility+!Loyalty | Description$ x");
    EXPECT_TRUE(activate.contains(QStringLiteral("static:CantBeActivated:param:CantBeActivated.Activator")))
        << activate.join(',').toStdString();
    // Overwhelming Splendor's own form is read since #3031.
    const QStringList enchanted = reasonsOf("S:Mode$ CantBeActivated | Activator$ Player.EnchantedBy | "
                                            "ValidSA$ Activated.!ManaAbility+!Loyalty | Description$ x");
    EXPECT_TRUE(enchanted.isEmpty()) << enchanted.join(',').toStdString();

    const QStringList draw = reasonsOf("S:Mode$ CantDraw | ValidPlayer$ You | EffectZone$ Command | Description$ x");
    EXPECT_TRUE(draw.contains(QStringLiteral("static:CantDraw:zone:Command"))) << draw.join(',').toStdString();
}
