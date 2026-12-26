// Made-up Forge-syntax cards (no card names are special-cased); the shapes are the ones the
// continuous AddAbility$ lines of the slice use.
//
// A reason that is still raised is asserted as such: the parser must not accept a line the server
// cannot run yet (the activation path pays the cost). Each such test names what is missing.

#include <gtest/gtest.h>
#include <libcockatrice/rules/ability_grant.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
CardFace face(const char *text)
{
    return CardScript::parse(QString::fromUtf8(text)).faces.value(0);
}

const char *kRelicHead = "Name:Test Relic\nManaCost:1\nTypes:Artifact\n";

CardFace relic(const char *body)
{
    return face((QByteArray(kRelicHead) + body).constData());
}

AbilityGrant grantOf(const CardFace &f)
{
    return AbilityGrant::parse(f.statics.value(0), f);
}

/// The reasons of the card's continuous line, with the grant's own parse state for a readable failure.
QStringList reasonsOf(const CardFace &f)
{
    const AbilityGrant grant = grantOf(f);
    const QStringList reasons = checkStaticLine(f, f.statics.value(0));
    if (reasons.isEmpty()) {
        return reasons;
    }
    QStringList detail = reasons;
    detail << QStringLiteral("[grant unsupported=") + grant.unsupported.join(QLatin1Char(',')) +
                  QStringLiteral(" abilitiesRun=") +
                  (grant.abilitiesRun ? QStringLiteral("yes") : QStringLiteral("no")) +
                  QStringLiteral(" activatedOnly=") +
                  (grant.activatedOnly ? QStringLiteral("yes") : QStringLiteral("no")) + QStringLiteral("]");
    return detail;
}

/// Whether @p reasons names @p reason (the tag a still-manual form keeps).
bool hasReason(const QStringList &reasons, const QString &reason)
{
    for (const QString &why : reasons) {
        if (why.startsWith(reason)) {
            return true;
        }
    }
    return false;
}
} // namespace

// A granted Pump that unattaches the granting card and grants a prevention keyword (Blinding Powder):
// t8-313 taught the grant to run an `Unattach<OriginalHost/...>` cost.
TEST(ContinuousGrantedCosts, PumpWithUnattachCostAndPreventionKeyword)
{
    const CardFace f =
        relic("S:Mode$ Continuous | AffectedDefined$ Equipped | Affected$ Creature | AddAbility$ Guard\n"
              "SVar:Guard:AB$ Pump | Cost$ Unattach<OriginalHost/Test Relic> | Defined$ Self | "
              "KW$ Prevent all combat damage that would be dealt to CARDNAME.\n");
    const QStringList reasons = reasonsOf(f);
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(",").toStdString();
}

// A granted Tap paid with `{T}` and the unattach of the granting card (Leonin Bola).
TEST(ContinuousGrantedCosts, TapWithTapAndUnattachCost)
{
    const CardFace f =
        relic("S:Mode$ Continuous | AffectedDefined$ Equipped | Affected$ Creature | AddAbility$ Bola\n"
              "SVar:Bola:AB$ Tap | Cost$ T Unattach<OriginalHost/Test Relic> | ValidTgts$ Creature\n");
    const QStringList reasons = reasonsOf(f);
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(",").toStdString();
}

// A granted loyalty Effect that installs a static ability on the emblem it makes (Teferi's Talent).
TEST(ContinuousGrantedCosts, LoyaltyEffectWithStaticGrant)
{
    const CardFace f =
        relic("S:Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Planeswalker | AddAbility$ Ult\n"
              "SVar:Ult:AB$ Effect | Cost$ SubCounter<12/LOYALTY> | Planeswalker$ True | Name$ Emblem | "
              "StaticAbilities$ InstantWalkers | Stackable$ False | Duration$ Permanent | AILogic$ Always\n"
              "SVar:InstantWalkers:Mode$ CastWithFlash | ValidCard$ Planeswalker.YouCtrl | ValidSA$ "
              "Activated.Loyalty | Caster$ You\n");
    const QStringList reasons = reasonsOf(f);
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(",").toStdString();
}

// A granted Pump paid with the untap symbol: `{3}, {Q}` (Umbral Mantle).
// The activation untaps the receiving creature for the `Q` (#3657).
TEST(ContinuousGrantedCosts, PumpWithUntapCost)
{
    const CardFace f =
        relic("S:Mode$ Continuous | AffectedDefined$ Equipped | Affected$ Creature | AddAbility$ Pump\n"
              "SVar:Pump:AB$ Pump | Cost$ 3 Q | NumAtt$ +2 | NumDef$ +2\n");
    const QStringList reasons = reasonsOf(f);
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(",").toStdString();
}

// A granted Token paid by removing two counters of a named type from the receiving permanent
// (Sporoloth Ancient). The activation takes the counters off the receiver (#3657). Two such parts in one cost
// are not paid, so that line stays manual.
TEST(ContinuousGrantedCosts, TokenWithCounterCost)
{
    const auto sap = [](const char *cost) {
        const QByteArray body = QByteArray("S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddAbility$ Sap\n"
                                           "SVar:Sap:AB$ Token | Cost$ ") +
                                cost + " | TokenScript$ g_1_1_saproling | TokenOwner$ You\n";
        return reasonsOf(relic(body.constData()));
    };
    const QString refusal = QStringLiteral("static-param:Continuous.AddAbility.Token");
    const QStringList read = sap("SubCounter<2/SPORE>");
    EXPECT_TRUE(read.isEmpty()) << read.join(",").toStdString();
    const QStringList twoParts = sap("SubCounter<2/SPORE> SubCounter<1/CHARGE>");
    EXPECT_TRUE(hasReason(twoParts, refusal)) << twoParts.join(",").toStdString();
}

// A granted Effect that hosts a prevention replacement for the cards it imprints and remembers
// (Torrent of Lava): the granting card is imprinted (`ImprintCards$ OriginalHost`, #3546), the receiving
// creature is remembered, and the line prevents 1 damage from the one to the other. An imprint form no
// reader knows keeps the grant manual.
TEST(ContinuousGrantedCosts, EffectWithPreventionReplacementReadsTheGrantorAsImprint)
{
    const auto torrent = [](const char *imprint) {
        const QByteArray body =
            QByteArray("S:Mode$ Continuous | Affected$ Creature | AddAbility$ Prevent | AddSVar$ StopPass | "
                       "EffectZone$ Stack\n"
                       "SVar:Prevent:AB$ Effect | Cost$ T | RememberObjects$ Self | ImprintCards$ ") +
            imprint +
            " | ReplacementEffects$ StopPass | ForgetOnMoved$ Battlefield\n"
            "SVar:StopPass:Event$ DamageDone | ActiveZones$ Command | ValidSource$ Card.IsImprinted | "
            "ValidTarget$ Card.IsRemembered | ReplaceWith$ StopHit | PreventionEffect$ True\n"
            "SVar:StopHit:DB$ ReplaceDamage | Amount$ 1 | SubAbility$ ExileIt\n"
            "SVar:ExileIt:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile\n";
        return reasonsOf(relic(body.constData()));
    };
    const QString refusal = QStringLiteral("static-param:Continuous.AddAbility.Effect");
    const QStringList read = torrent("OriginalHost");
    EXPECT_FALSE(hasReason(read, refusal)) << read.join(",").toStdString();
    const QStringList unknown = torrent("NoSuchForm");
    EXPECT_TRUE(hasReason(unknown, refusal)) << unknown.join(",").toStdString();
}

// A granted SacrificeAll that makes the granting card's controller sacrifice it and draw
// (Hold for Ransom). The grantor is the Aura that granted the ability: Defined$ OriginalHost,
// its Controller$ OriginalHostController and the Draw's Defined$ OriginalHostController are read.
TEST(ContinuousGrantedCosts, SacrificeAllReadsTheGrantorAndItsController)
{
    const CardFace f =
        relic("S:Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | AddAbility$ Ransom | "
              "Secondary$ True\n"
              "SVar:Ransom:AB$ SacrificeAll | Cost$ 7 | Defined$ OriginalHost | Controller$ "
              "OriginalHostController | SubAbility$ Draw | SorcerySpeed$ True | AILogic$ Always\n"
              "SVar:Draw:DB$ Draw | Defined$ OriginalHostController\n");
    const QStringList reasons = reasonsOf(f);
    EXPECT_FALSE(hasReason(reasons, QStringLiteral("static-param:Continuous.AddAbility.SacrificeAll")))
        << reasons.join(",").toStdString();
}
