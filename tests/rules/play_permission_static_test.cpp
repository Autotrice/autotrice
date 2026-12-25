// Static lines below are made-up values in Forge syntax; no card scripts are copied.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/play_permission_static.h>

using namespace rules;

namespace
{
PlayPermissionStatic permission(const char *line)
{
    return PlayPermissionStatic::parse(ScriptAbility::parse(QString::fromLatin1(line)));
}
} // namespace

TEST(PlayPermissionStatic, SecondaryOnlyHidesTheDescription)
{
    const PlayPermissionStatic p = permission("Mode$ Continuous | Affected$ Land.TopLibrary+YouCtrl | "
                                              "AffectedZone$ Library | MayPlay$ True | Secondary$ True");
    EXPECT_TRUE(p.isSupported()) << p.reasons.join(',').toStdString();
    EXPECT_TRUE(p.topOnly);
}

TEST(PlayPermissionStatic, DontGrantZonePermissionsIsAPriceOnlyLine)
{
    const PlayPermissionStatic p =
        permission("Mode$ Continuous | Affected$ Card.nonLand+cmcLE3 | AffectedZone$ Hand,Graveyard,Library,Exile | "
                   "MayPlay$ True | MayPlayWithoutManaCost$ True | MayPlayDontGrantZonePermissions$ True");
    EXPECT_TRUE(p.present);
    EXPECT_TRUE(p.costOnly);
    EXPECT_TRUE(p.reasons.isEmpty()) << p.reasons.join(',').toStdString();
    EXPECT_FALSE(p.isSupported()); // nothing for the server to list

    const PlayPermissionStatic single = permission("Mode$ Continuous | Affected$ Card.YouOwn | AffectedZone$ Hand | "
                                                   "MayPlay$ True | MayPlayDontGrantZonePermissions$ True");
    EXPECT_TRUE(single.reasons.isEmpty()) << single.reasons.join(',').toStdString();

    // Without the word a Hand permission over a selector that can reach another hand is still refused, and a
    // False value is not read.
    EXPECT_TRUE(permission("Mode$ Continuous | Affected$ Card.nonLand | AffectedZone$ Hand | MayPlay$ True")
                    .reasons.contains(QStringLiteral("mayplay:zone.Hand")));
    EXPECT_FALSE(permission("Mode$ Continuous | Affected$ Card.YouOwn | AffectedZone$ Hand | MayPlay$ True | "
                            "MayPlayDontGrantZonePermissions$ False")
                     .reasons.isEmpty());
}

TEST(PlayPermissionStatic, OwnHandOnlyLineIsAPriceOnlyLine)
{
    const PlayPermissionStatic p =
        permission("Mode$ Continuous | Affected$ Card.nonLand+YouOwn | AffectedZone$ Hand | MayPlay$ True | "
                   "MayPlayWithoutManaCost$ True | MayPlayLimit$ 1 | Condition$ PlayerTurn");
    EXPECT_TRUE(p.costOnly);
    EXPECT_TRUE(p.reasons.isEmpty()) << p.reasons.join(',').toStdString();
    EXPECT_FALSE(p.isSupported()); // nothing for the server to list: a hand card is already castable

    const PlayPermissionStatic two =
        permission("Mode$ Continuous | Affected$ Card.Instant+YouOwn,Card.Sorcery+YouCtrl | AffectedZone$ Hand | "
                   "MayPlay$ True | MayPlayWithoutManaCost$ True");
    EXPECT_TRUE(two.costOnly);
    EXPECT_TRUE(two.reasons.isEmpty()) << two.reasons.join(',').toStdString();

    // One alternative with no owner word could reach an opponent's hand: stays manual.
    EXPECT_TRUE(permission("Mode$ Continuous | Affected$ Card.Instant+YouOwn,Card.Sorcery | AffectedZone$ Hand | "
                           "MayPlay$ True | MayPlayWithoutManaCost$ True")
                    .reasons.contains(QStringLiteral("mayplay:zone.Hand")));
    // YouDontOwn reaches other hands too.
    EXPECT_TRUE(permission("Mode$ Continuous | Affected$ Card.YouDontOwn | AffectedZone$ Hand | MayPlay$ True")
                    .reasons.contains(QStringLiteral("mayplay:zone.Hand")));
}

TEST(PlayPermissionStatic, SecondaryDoesNotHideALimit)
{
    // LIVE-LIMIT: a card's own static naming every matching card in the zone (Muldrotha, Karador), not just a
    // remembered/exiled set, is supported too.
    const PlayPermissionStatic p = permission("Mode$ Continuous | Affected$ Land.YouOwn | AffectedZone$ Graveyard | "
                                              "MayPlay$ True | MayPlayLimit$ 1 | Secondary$ True");
    EXPECT_TRUE(p.isSupported()) << p.reasons.join(',').toStdString();
    EXPECT_EQ(p.limit, 1);
}

TEST(PlayPermissionStatic, APositiveLimitIsSupported)
{
    const PlayPermissionStatic p = permission(
        "Mode$ Continuous | Affected$ Land.YouOwn | AffectedZone$ Graveyard | MayPlay$ True | MayPlayLimit$ 2");
    EXPECT_TRUE(p.isSupported()) << p.reasons.join(',').toStdString();
    EXPECT_EQ(p.limit, 2);

    const PlayPermissionStatic zero = permission(
        "Mode$ Continuous | Affected$ Land.YouOwn | AffectedZone$ Graveyard | MayPlay$ True | MayPlayLimit$ 0");
    EXPECT_FALSE(zero.isSupported());
    EXPECT_EQ(zero.reasons, QStringList{QStringLiteral("mayplay:limit")});
}

TEST(PlayPermissionStatic, OneCastAmongRememberedCardsIsReadAndExileStackIsExile)
{
    const PlayPermissionStatic p = permission("Mode$ Continuous | AffectedZone$ Exile,Stack | MayPlay$ True | "
                                              "Affected$ Instant.IsRemembered,Sorcery.IsRemembered | MayPlayLimit$ 1");
    EXPECT_TRUE(p.isSupported()) << p.reasons.join(',').toStdString();
    EXPECT_EQ(p.limit, 1);
    EXPECT_EQ(p.zone, QStringLiteral("Exile"));
}

TEST(PlayPermissionStatic, OneCastAmongCardsExiledWithSourceIsRead)
{
    const PlayPermissionStatic p = permission("Mode$ Continuous | AffectedZone$ Exile | MayPlay$ True | "
                                              "Affected$ Card.nonLand+cmcLEX+ExiledWithSource+ThisTurnEntered | "
                                              "MayPlayLimit$ 1 | MayPlayWithoutManaCost$ True");
    EXPECT_TRUE(p.isSupported()) << p.reasons.join(',').toStdString();
    EXPECT_EQ(p.limit, 1);
    EXPECT_TRUE(p.affected.usesX());
}

TEST(PlayPermissionStatic, MixingRememberedAndExiledWithSourceAlternativesIsRead)
{
    const PlayPermissionStatic p = permission("Mode$ Continuous | AffectedZone$ Exile | MayPlay$ True | "
                                              "Affected$ Instant.IsRemembered,Sorcery.ExiledWithSource | "
                                              "MayPlayLimit$ 1");
    EXPECT_TRUE(p.isSupported()) << p.reasons.join(',').toStdString();
    EXPECT_EQ(p.limit, 1);
}

TEST(PlayPermissionStatic, ValidAfterStackIsReadForSpellsAndOtherFormsKeepAReason)
{
    const PlayPermissionStatic cheap = permission("Mode$ Continuous | Affected$ Land.TopLibrary+YouCtrl,"
                                                  "Card.TopLibrary+nonLand+YouCtrl | ValidAfterStack$ Spell.cmcGE4 | "
                                                  "AffectedZone$ Library | MayPlay$ True");
    EXPECT_TRUE(cheap.isSupported()) << cheap.reasons.join(',').toStdString();
    EXPECT_TRUE(cheap.topOnly);
    const PlayPermissionStatic kind = permission("Mode$ Continuous | Affected$ Knight.YouCtrl | "
                                                 "ValidAfterStack$ Spell.Knight | MayPlay$ True | "
                                                 "AffectedZone$ Graveyard");
    EXPECT_TRUE(kind.isSupported()) << kind.reasons.join(',').toStdString();
    // A "Card" alternative can be a land or a spell: both halves are kept.
    const PlayPermissionStatic split = permission("Mode$ Continuous | Affected$ Card.YouOwn | "
                                                  "ValidAfterStack$ Spell.nonCreature | MayPlay$ True | "
                                                  "AffectedZone$ Exile");
    EXPECT_TRUE(split.isSupported()) << split.reasons.join(',').toStdString();
    for (const char *odd : {"Ability.IsTargeting", "Spell.Knight,Spell.Elf", "Creature"}) {
        const PlayPermissionStatic p = permission(
            QString(
                "Mode$ Continuous | Affected$ Card.YouOwn | ValidAfterStack$ %1 | MayPlay$ True | AffectedZone$ Exile")
                .arg(odd)
                .toLatin1()
                .constData());
        EXPECT_TRUE(p.reasons.contains("mayplay:valid-after-stack")) << odd;
    }
}

TEST(PlayPermissionStatic, MayPlayOnFaceDownExileIsTheSamePermission)
{
    // Face-down is a property of the card, not of the line: Gonti's own form reads cleanly with its price word.
    const PlayPermissionStatic p = permission("Mode$ Continuous | MayPlay$ True | MayPlayIgnoreType$ True | "
                                              "Affected$ Card.IsRemembered+nonLand | AffectedZone$ Exile");
    EXPECT_TRUE(p.isSupported()) << p.reasons.join(",").toStdString();
    EXPECT_TRUE(p.ignoreType);
    EXPECT_EQ(p.zone, "Exile");
}

TEST(PlayPermissionStatic, EffectManaConvertIsReadAndARestrictingOneStaysManual)
{
    const QMap<QString, QString> svars{
        {"Conv", "Mode$ ManaConvert | ValidPlayer$ You | ManaConversion$ White->AnyColor"},
        {"Dawn", "Mode$ ManaConvert | ValidPlayer$ You | ManaConversion$ White->AnyColor nonWhite<-C"},
        {"Once",
         "Mode$ ManaConvert | ValidPlayer$ You | ValidSA$ Spell | Optional$ True | ManaConversion$ AnyType->AnyType"},
    };
    auto reasons = [&](const char *svar) {
        return EffectStaticSpec::parse(
                   ScriptAbility::parse(QStringLiteral("DB$ Effect | StaticAbilities$ %1").arg(QLatin1String(svar))),
                   svars)
            .reasons;
    };
    EXPECT_EQ(reasons("Conv"), QStringList{});
    EXPECT_FALSE(reasons("Dawn").isEmpty());
    EXPECT_FALSE(reasons("Once").isEmpty());
}

int main(int argc, char **argv)
{
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}

TEST(PlayPermissionStatic, MayPlayPlayerNamesWhoHoldsThePermission)
{
    const char *base = "Mode$ Continuous | Affected$ Card.Other | AffectedZone$ Exile | MayPlay$ True | ";
    const PlayPermissionStatic owner = permission((QByteArray(base) + "MayPlayPlayer$ CardOwner").constData());
    EXPECT_TRUE(owner.isSupported()) << owner.reasons.join(',').toStdString();
    EXPECT_EQ(owner.who, PlayPermissionStatic::Who::CardOwner);

    const PlayPermissionStatic active = permission((QByteArray(base) + "MayPlayPlayer$ ActivePlayer").constData());
    EXPECT_TRUE(active.isSupported()) << active.reasons.join(',').toStdString();
    EXPECT_EQ(active.who, PlayPermissionStatic::Who::ActivePlayer);

    const PlayPermissionStatic exiler = permission((QByteArray(base) + "MayPlayPlayer$ Exiler").constData());
    EXPECT_FALSE(exiler.isSupported());
    EXPECT_TRUE(exiler.reasons.contains(QStringLiteral("mayplay:param.MayPlayPlayer")));

    const PlayPermissionStatic plain = permission((QByteArray(base)).constData());
    EXPECT_EQ(plain.who, PlayPermissionStatic::Who::You);
}

TEST(PlayPermissionStatic, MayPlayWithFlashIsReadForAListedPermissionOnly)
{
    const PlayPermissionStatic listed = permission("Mode$ Continuous | Affected$ Card.IsRemembered | "
                                                   "AffectedZone$ Exile | MayPlay$ True | MayPlayWithFlash$ True");
    EXPECT_TRUE(listed.isSupported()) << listed.reasons.join(',').toStdString();
    EXPECT_TRUE(listed.withFlash);

    const PlayPermissionStatic priceOnly =
        permission("Mode$ Continuous | Affected$ Card.nonLand | AffectedZone$ Hand | MayPlay$ True | "
                   "MayPlayWithFlash$ True | MayPlayDontGrantZonePermissions$ True");
    // t8-328: the flash on a price-only line is read straight from the line by the server, so it is no longer refused.
    EXPECT_FALSE(priceOnly.reasons.contains(QStringLiteral("mayplay:flash-cost-only")));
    EXPECT_TRUE(priceOnly.costOnly);
    // A hand-only line that is not marked price-only still has nothing to carry its flash.
    const PlayPermissionStatic handOnly = permission("Mode$ Continuous | Affected$ Card.nonLand+YouOwn | AffectedZone$ "
                                                     "Hand | MayPlay$ True | MayPlayWithFlash$ True");
    EXPECT_TRUE(handOnly.reasons.contains(QStringLiteral("mayplay:flash-cost-only")));

    const PlayPermissionStatic odd = permission("Mode$ Continuous | Affected$ Card.IsRemembered | "
                                                "AffectedZone$ Exile | MayPlay$ True | MayPlayWithFlash$ Maybe");
    EXPECT_TRUE(odd.reasons.contains(QStringLiteral("mayplay:param.MayPlayWithFlash")));
}
