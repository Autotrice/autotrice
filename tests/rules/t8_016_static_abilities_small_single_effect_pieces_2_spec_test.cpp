// t8-016: static abilities, small single-effect pieces (2 of 4). Scripts are the real Forge cards named by the
// slice's reason tags (the tests skip without FORGE_CARDSFOLDER); the synthetic forms are made up.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/script_support.h>

#include <QFile>

using namespace rules;

namespace
{
QString cardsFolder()
{
    return qEnvironmentVariable("FORGE_CARDSFOLDER");
}

/// Every reason checkSupport reports for @p file's first face, in order.
QStringList cardReasons(const QString &file)
{
    QFile f(cardsFolder() + QLatin1Char('/') + file);
    if (!f.open(QIODevice::ReadOnly)) {
        return {QStringLiteral("missing:") + file};
    }
    const CardScript script = CardScript::parse(QString::fromUtf8(f.readAll()));
    if (script.faces.isEmpty()) {
        return {QStringLiteral("unparsed:") + file};
    }
    const FaceSupport support = checkSupport(script.faces[0]);
    QStringList out = support.vetoReasons;
    for (const AbilitySupport &ability : support.abilities) {
        out.append(ability.reasons);
    }
    return out;
}

/// No reason of @p file starts with @p prefix.
void expectNoReason(const QString &file, const QString &prefix)
{
    const QStringList reasons = cardReasons(file);
    for (const QString &reason : reasons) {
        EXPECT_FALSE(reason.startsWith(prefix)) << file.toStdString() << ": " << reason.toStdString();
    }
}

QStringList effectReasons(const QString &link, const QMap<QString, QString> &svars)
{
    return EffectStaticSpec::parse(ScriptAbility::parse(link), svars).reasons;
}
} // namespace

// CAST-FLASH-EFFECT: the server reads a CastWithFlash static hosted by an Effect for loyalty abilities
// (activationHasFlash: Jace's Machinations, Teferi, Temporal Archmage).
TEST(T8_016StaticPieces2, EffectHostedFlashCoversLoyaltyAbilities)
{
    const QStringList reasons =
        effectReasons(QStringLiteral("DB$ Effect | StaticAbilities$ S"),
                      {{"S", "Mode$ CastWithFlash | ValidCard$ Planeswalker.Jace+YouCtrl | ValidSA$ Activated.Loyalty "
                             "| Caster$ You"}});
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(',').toStdString();
}

// CAST-FLASH-EFFECT: AffectedZone$ is never read for flash (Winding Canyons names every zone), so it is no reason.
TEST(T8_016StaticPieces2, EffectHostedFlashIgnoresAffectedZoneList)
{
    const QStringList reasons =
        effectReasons(QStringLiteral("DB$ Effect | StaticAbilities$ S"),
                      {{"S", "Mode$ CastWithFlash | ValidCard$ Creature | ValidSA$ Spell | Caster$ You | "
                             "AffectedZone$ Exile,Graveyard,Hand,Library,Command"}});
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(',').toStdString();
}

// UNTAP-OTHER-EFFECT: an Effect (an emblem) may host the untap-step static (Teferi, Who Slows the Sunset).
TEST(T8_016StaticPieces2, EffectHostedUntapOtherPlayerIsRead)
{
    const QStringList reasons =
        effectReasons(QStringLiteral("DB$ Effect | StaticAbilities$ S | Duration$ Permanent"),
                      {{"S", "Mode$ UntapOtherPlayer | ValidCard$ Permanent.YouCtrl | ValidPlayer$ Opponent"}});
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(',').toStdString();
}

class RealScriptsTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        if (cardsFolder().isEmpty()) {
            GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
        }
    }
};

// The three flash effect statics: two loyalty (Jace's Machinations, Teferi, Temporal Archmage) and one spell with
// every zone named (Winding Canyons).
TEST_F(RealScriptsTest, FlashStaticsFromEffectsAreRead)
{
    for (const char *file : {"j/jaces_machinations.txt", "t/teferi_temporal_archmage.txt", "w/winding_canyons.txt"}) {
        expectNoReason(QLatin1String(file), QStringLiteral("static:flash"));
    }
}

TEST_F(RealScriptsTest, UntapOtherPlayerEmblemIsRead)
{
    expectNoReason(QStringLiteral("t/teferi_who_slows_the_sunset.txt"),
                   QStringLiteral("static:mode.UntapOtherPlayer"));
}

// Forms of the slice's tags already accepted on develop, pinned here so they stay accepted.
TEST_F(RealScriptsTest, EffectHostedCantBeCastFormsStayRead)
{
    for (const char *file : {"a/abeyance.txt", "c/cease_fire.txt", "c/conjurers_ban.txt", "i/innocuous_researcher.txt",
                             "m/moonhold.txt", "o/orims_chant.txt", "p/permission_denied.txt",
                             "r/ranger_captain_of_eos.txt", "s/silence.txt"}) {
        expectNoReason(QLatin1String(file), QStringLiteral("static:mode.CantBeCast"));
    }
}

TEST_F(RealScriptsTest, EffectHostedCantPlayLandFormsStayRead)
{
    for (const char *file : {"m/moonhold.txt", "p/pardic_miner.txt", "s/solfatara.txt", "t/turf_wound.txt"}) {
        expectNoReason(QLatin1String(file), QStringLiteral("static:mode.CantPlayLand"));
    }
}

TEST_F(RealScriptsTest, CanAttackDefenderSelfFormIsRead)
{
    expectNoReason(QStringLiteral("c/colossus_of_akros.txt"), QStringLiteral("static:CanAttackDefender"));
}
