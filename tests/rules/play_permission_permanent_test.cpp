// Static lines below are made-up values in Forge syntax; no card scripts are copied.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/play_permission_static.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

TEST(PlayPermissionPermanent, PermanentCardInGraveyardIsSupported)
{
    const PlayPermissionStatic p = PlayPermissionStatic::parse(ScriptAbility::parse(
        QStringLiteral("Mode$ Continuous | Affected$ Card.Permanent+YouOwn | MayPlay$ True | AffectedZone$ Graveyard")));
    EXPECT_TRUE(p.isSupported()) << p.reasons.join(',').toStdString();

    const CardScript script = CardScript::parse(QStringLiteral(
        "Name:Test Permanent Grave\nTypes:Planeswalker\n"
        "S:Mode$ Continuous | Affected$ Card.Permanent+YouOwn | MayPlay$ True | AffectedZone$ Graveyard\n"));
    const FaceSupport fs = checkSupport(script.faces.first());
    EXPECT_FALSE(fs.vetoed) << fs.vetoReasons.join(',').toStdString();
}

TEST(PlayPermissionPermanent, BarePermanentCardIsSupported)
{
    const PlayPermissionStatic p = PlayPermissionStatic::parse(ScriptAbility::parse(
        QStringLiteral("Mode$ Continuous | Affected$ Card.Permanent | MayPlay$ True | AffectedZone$ Exile")));
    EXPECT_TRUE(p.isSupported()) << p.reasons.join(',').toStdString();
}
