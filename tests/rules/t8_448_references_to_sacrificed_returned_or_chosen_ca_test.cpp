// t8-448: references to sacrificed, returned or chosen cards.
//
// Hold for Ransom's shape: a granted activated ability sacrifices the Aura that granted it and draws for that
// Aura's controller. Made-up Forge-syntax cards; no card name is special-cased.
//
// A reason that is still raised is asserted as such: the parser must not accept a line the server cannot run yet.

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

/// The reasons of the card's continuous line.
QStringList staticReasons(const CardFace &f)
{
    return checkStaticLine(f, f.statics.value(0));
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

// The granted ability of Hold for Ransom: Defined$ OriginalHost sacrifices the Aura that granted the ability,
// Controller$ OriginalHostController is that Aura's controller (the player who sacrifices it), and the Draw
// names the same player.
TEST(T8_448References, GrantedSacrificeAllReadsTheGrantorAndItsController)
{
    const CardFace f =
        relic("S:Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | AddAbility$ Ransom | "
              "Secondary$ True\n"
              "SVar:Ransom:AB$ SacrificeAll | Cost$ 7 | Defined$ OriginalHost | Controller$ "
              "OriginalHostController | SubAbility$ Draw | SorcerySpeed$ True | AILogic$ Always\n"
              "SVar:Draw:DB$ Draw | Defined$ OriginalHostController\n");
    const QStringList reasons = staticReasons(f);
    EXPECT_FALSE(hasReason(reasons, QStringLiteral("static-param:Continuous.AddAbility")))
        << reasons.join(",").toStdString();
    EXPECT_FALSE(hasReason(reasons, QStringLiteral("granted:defined:SacrificeAll.OriginalHost")))
        << reasons.join(",").toStdString();
    EXPECT_FALSE(hasReason(reasons, QStringLiteral("granted:param:SacrificeAll.Controller")))
        << reasons.join(",").toStdString();
    EXPECT_FALSE(hasReason(reasons, QStringLiteral("granted:defined:Draw.OriginalHostController")))
        << reasons.join(",").toStdString();
}

// Controller$ OriginalHostController names the controller of the card Defined$ OriginalHost reads: without that
// Defined$ form there is no card whose controller it could mean, so it stays manual.
TEST(T8_448References, OriginalHostControllerNeedsOriginalHost)
{
    const CardFace f = relic("A:AB$ SacrificeAll | Cost$ 7 | Defined$ Self | Controller$ OriginalHostController\n");
    EXPECT_TRUE(hasReason(checkSupport(f).abilities.value(0).reasons, QStringLiteral("param:SacrificeAll.Controller")));
}

// Any other Controller$ form on SacrificeAll still stays manual.
TEST(T8_448References, SacrificeAllStillRefusesAnotherController)
{
    const CardFace f = relic("A:AB$ SacrificeAll | Cost$ 7 | Defined$ Self | Controller$ TargetedController\n");
    EXPECT_TRUE(hasReason(checkSupport(f).abilities.value(0).reasons, QStringLiteral("param:SacrificeAll.Controller")));
}

// ConditionDefined$ Returned reads the card a `Return<N/...>` cost returned, recorded when the cost is paid.
TEST(T8_448References, ConditionDefinedReturnedReadsTheReturnedCostCard)
{
    const CardFace f = face("Name:Test Sage\nManaCost:1 U\nTypes:Creature Wizard\nPT:1/3\n"
                            "A:AB$ Draw | Cost$ T Return<1/Land> | NumCards$ 1 | SubAbility$ DBDiscard\n"
                            "SVar:DBDiscard:DB$ Discard | ConditionDefined$ Returned | ConditionPresent$ "
                            "Land.hasANonBasicLandType | ConditionCompare$ EQ0 | Defined$ You | NumCards$ 1 | "
                            "Mode$ TgtChoose\n");
    const QStringList reasons = checkSupport(f).abilities.value(0).reasons;
    EXPECT_FALSE(hasReason(reasons, QStringLiteral("defined:Returned"))) << reasons.join(",").toStdString();
}

// Without a Return cost there is no returned card for the gate to read, so it stays manual.
TEST(T8_448References, ConditionDefinedReturnedNeedsAReturnCost)
{
    const CardFace f = face("Name:Test Sage\nManaCost:1 U\nTypes:Creature Wizard\nPT:1/3\n"
                            "A:AB$ Draw | Cost$ T | NumCards$ 1 | SubAbility$ DBDiscard\n"
                            "SVar:DBDiscard:DB$ Discard | ConditionDefined$ Returned | ConditionPresent$ Land | "
                            "Defined$ You | NumCards$ 1 | Mode$ TgtChoose\n");
    EXPECT_TRUE(hasReason(checkSupport(f).abilities.value(0).reasons, QStringLiteral("defined:Returned")));
}
