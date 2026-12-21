// t6-static-mayplay: the remaining MayPlay sub-reasons, second pass. Scripts are made-up cards; the shapes are the
// ones Forge cards use (a Duration on an effect's static, an ActivationZone repeating EffectZone, a self permission
// with no Affected$, third SVar checks, MayPlayPlayer$ Player, and exile references judged from the effect source).

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/play_permission_static.h>

using namespace rules;

namespace
{
PlayPermissionStatic playOf(const char *line)
{
    return PlayPermissionStatic::parse(ScriptAbility::parse(QString::fromUtf8(line)));
}

bool names(const QStringList &reasons, const char *reason)
{
    return reasons.contains(QLatin1String(reason));
}

QString joined(const QStringList &reasons)
{
    return reasons.join(QLatin1Char(','));
}
} // namespace

// An Effect's MayPlay static often carries the Effect's own Duration. A static has no duration of its own, so
// `Permanent` (and the host-leaves spelling) is read; any other value keeps the reason.
TEST(T6StaticMayplaySpecTest, DurationOfAHostedStaticIsRead)
{
    const PlayPermissionStatic permanent =
        playOf("Mode$ Continuous | MayPlay$ True | Affected$ Land.IsRemembered | AffectedZone$ Exile | "
               "Secondary$ True | Duration$ Permanent");
    EXPECT_TRUE(permanent.isSupported()) << joined(permanent.reasons).toStdString();

    const PlayPermissionStatic hosted =
        playOf("Mode$ Continuous | MayPlay$ True | Affected$ Card.IsRemembered | AffectedZone$ Exile | "
               "Duration$ UntilHostLeavesPlay");
    EXPECT_TRUE(hosted.isSupported()) << joined(hosted.reasons).toStdString();

    const PlayPermissionStatic odd =
        playOf("Mode$ Continuous | MayPlay$ True | Affected$ Card.IsRemembered | AffectedZone$ Exile | "
               "Duration$ UntilEndOfTurn");
    EXPECT_TRUE(names(odd.reasons, "mayplay:param.Duration")) << joined(odd.reasons).toStdString();
}

// ActivationZone$ on a static says where the host must be, exactly like EffectZone$. It is read when every zone it
// names is already covered, and stays manual when it names another one.
TEST(T6StaticMayplaySpecTest, ActivationZoneRepeatsEffectZone)
{
    const PlayPermissionStatic covered =
        playOf("Mode$ Continuous | Affected$ Card.Self | MayPlay$ True | AffectedZone$ Graveyard | "
               "EffectZone$ Graveyard | MayPlayAltManaCost$ U U U U ExileFromGrave<4/Instant;Sorcery/instant or "
               "sorcery cards> | ActivationZone$ Graveyard");
    EXPECT_TRUE(covered.isSupported()) << joined(covered.reasons).toStdString();

    const PlayPermissionStatic elsewhere =
        playOf("Mode$ Continuous | Affected$ Card.Self | MayPlay$ True | AffectedZone$ Graveyard | "
               "EffectZone$ Graveyard | ActivationZone$ Hand");
    EXPECT_TRUE(names(elsewhere.reasons, "mayplay:param.ActivationZone")) << joined(elsewhere.reasons).toStdString();
}

// A MayPlay static with no Affected$ is about the card itself, as every other Continuous static defaults to Self.
TEST(T6StaticMayplaySpecTest, MissingAffectedDefaultsToTheCardItself)
{
    const PlayPermissionStatic self = playOf("Mode$ Continuous | MayPlay$ True | AffectedZone$ Exile");
    EXPECT_FALSE(names(self.reasons, "mayplay:no-affected")) << joined(self.reasons).toStdString();
    EXPECT_TRUE(self.affected.isSupported()) << self.reasons.join(',').toStdString();
}

// CheckThirdSVar$ is a gate like the first two, and CharacteristicDefining$ True only says the static works in
// every zone. Neither is a reason to refuse the permission.
TEST(T6StaticMayplaySpecTest, ThirdSVarAndCharacteristicDefiningAreRead)
{
    const PlayPermissionStatic p =
        playOf("Mode$ Continuous | CharacteristicDefining$ True | CheckSVar$ X | CheckSecondSVar$ Y | "
               "CheckThirdSVar$ Z | MayPlay$ True | MayPlayWithoutManaCost$ True | MayPlayWithFlash$ True | "
               "MayPlayDontGrantZonePermissions$ True");
    EXPECT_FALSE(names(p.reasons, "mayplay:param.CheckThirdSVar")) << joined(p.reasons).toStdString();
    EXPECT_FALSE(names(p.reasons, "mayplay:param.CharacteristicDefining")) << joined(p.reasons).toStdString();
    EXPECT_FALSE(names(p.reasons, "mayplay:no-affected")) << joined(p.reasons).toStdString();
    EXPECT_TRUE(p.condition.isSupported()) << joined(p.condition.reasons).toStdString();

    const PlayPermissionStatic odd =
        playOf("Mode$ Continuous | CharacteristicDefining$ Maybe | Affected$ Card.Self | AffectedZone$ Exile | "
               "MayPlay$ True");
    EXPECT_TRUE(names(odd.reasons, "mayplay:param.CharacteristicDefining")) << joined(odd.reasons).toStdString();
}

// MayPlayPlayer$ Player means every player may play the affected card, so the server lists it for each of them.
// Exiler (the player who exiled the card) is not tracked and stays manual.
TEST(T6StaticMayplaySpecTest, MayPlayPlayerPlayerIsEveryPlayer)
{
    const PlayPermissionStatic any = playOf("Mode$ Continuous | Affected$ Creature.nonLand+cmcLE3 | MayPlay$ True | "
                                            "MayPlayPlayer$ Player | MayPlayWithoutManaCost$ True | "
                                            "MayPlayDontGrantZonePermissions$ True");
    EXPECT_EQ(any.who, PlayPermissionStatic::Who::AnyPlayer);
    EXPECT_FALSE(names(any.reasons, "mayplay:param.MayPlayPlayer")) << joined(any.reasons).toStdString();

    const PlayPermissionStatic exiler = playOf("Mode$ Continuous | Affected$ Card.ExiledWithSource | "
                                               "AffectedZone$ Exile | MayPlay$ True | MayPlayPlayer$ Exiler");
    EXPECT_TRUE(names(exiler.reasons, "mayplay:param.MayPlayPlayer")) << joined(exiler.reasons).toStdString();
}

// An Effect's cards are "exiled with EFFECTSOURCE": from the effect source that is the same set as
// ExiledWithSource, which the server tracks for stored grants.
TEST(T6StaticMayplaySpecTest, ExiledWithEffectSourceIsTheEffectSourcesExile)
{
    const char *lines[] = {
        "Mode$ Continuous | Affected$ Card.ExiledWithEffectSource+YouOwn | AffectedZone$ Exile | MayPlay$ True",
        "Mode$ Continuous | Affected$ Card.ExiledWithEffectSource | AffectedZone$ Exile | MayPlay$ True | "
        "MayPlayWithoutManaCost$ True | MayPlayLimit$ 1",
        "Mode$ Continuous | Affected$ Creature.ExiledWithEffectSource+nonLand | AffectedZone$ Exile | "
        "MayPlay$ True | MayPlayLimit$ 1",
    };
    for (const char *line : lines) {
        const PlayPermissionStatic p = playOf(line);
        EXPECT_TRUE(p.isSupported()) << line << ": " << joined(p.reasons).toStdString();
    }
}

// A price-only line lists nothing, so a selector mixing top-of-library with another zone is not refused on position.
TEST(T6StaticMayplaySpecTest, PriceOnlyLineDoesNotMindAMixedTopSelector)
{
    const PlayPermissionStatic p =
        playOf("Mode$ Continuous | MayPlay$ True | MayPlayWithoutManaCost$ True | MayPlayLimit$ 1 | "
               "MayPlayDontGrantZonePermissions$ True | Affected$ Card.nonLand+TopLibrary+YouCtrl,Card.nonLand+YouOwn "
               "| AffectedZone$ Library,Hand | Condition$ PlayerTurn");
    EXPECT_FALSE(names(p.reasons, "mayplay:top-library-mixed")) << joined(p.reasons).toStdString();

    // A real library permission still needs every alternative to name the top card.
    const PlayPermissionStatic mixed =
        playOf("Mode$ Continuous | MayPlay$ True | Affected$ Card.TopLibrary+YouCtrl,Card.YouOwn | "
               "AffectedZone$ Library | MayLookAt$ Player");
    EXPECT_TRUE(names(mixed.reasons, "mayplay:top-library-mixed")) << joined(mixed.reasons).toStdString();
}

// A card exiled with the source is also what `Imprinted` names for type sharing: the combined reference is read as
// the imprint.
TEST(T6StaticMayplaySpecTest, SharesCardTypeWithImprintedExiledWithSourceIsTheImprint)
{
    const PlayPermissionStatic p =
        playOf("Mode$ Continuous | EffectZone$ Battlefield | Affected$ Card.nonLand+TopLibrary+YouCtrl+"
               "sharesCardTypeWith Imprinted.ExiledWithSource | AffectedZone$ Library | MayPlay$ True | "
               "MayPlayLimit$ 1");
    EXPECT_TRUE(p.isSupported()) << joined(p.reasons).toStdString();
}
