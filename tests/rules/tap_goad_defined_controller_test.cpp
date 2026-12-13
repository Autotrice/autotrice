// TargetsWithDefinedController$ naming a triggered player on a targeted Tap or Goad: supported only behind a trigger
// whose event fills that player (the server reads it from the offered trigger when it reads the targets).

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

static CardFace faceWith(const QString &trigger, const QString &effect)
{
    CardFace f;
    f.triggers.append(ScriptAbility::parse(trigger));
    f.svars.insert("TrigGo", effect);
    return f;
}

static const char *kAttacks =
    "Mode$ Attacks | ValidCard$ Creature.YouCtrl | TriggerZones$ Battlefield | Execute$ TrigGo";
static const char *kNoRecord =
    "Mode$ Phase | Phase$ Draw | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigGo";

TEST(TapGoadDefinedController, SupportedBehindAnAttacksTrigger)
{
    for (const char *effect :
         {"DB$ Tap | ValidTgts$ Creature | TargetsWithDefinedController$ TriggeredDefendingPlayer",
          "DB$ Goad | ValidTgts$ Creature | TargetsWithDefinedController$ TriggeredDefendingPlayer"}) {
        const auto r = checkSupport(faceWith(kAttacks, effect)).abilities[0];
        EXPECT_TRUE(r.supported) << effect << ": " << qPrintable(r.reasons.join(","));
    }
}

TEST(TapGoadDefinedController, StaysManualWhenTheEventDoesNotFillThePlayer)
{
    const auto r = checkSupport(faceWith(kNoRecord, "DB$ Tap | ValidTgts$ Creature | "
                                                    "TargetsWithDefinedController$ TriggeredDefendingPlayer"))
                       .abilities[0];
    EXPECT_FALSE(r.supported);
    EXPECT_TRUE(r.reasons.contains("param:Tap.TargetsWithDefinedController"));
}

TEST(TapGoadDefinedController, StaysManualOnAnActivatedAbility)
{
    for (const char *api : {"Tap", "Goad"}) {
        CardFace f;
        f.abilities.append(ScriptAbility::parse(QStringLiteral("AB$ %1 | Cost$ T | ValidTgts$ Creature | "
                                                               "TargetsWithDefinedController$ TriggeredDefendingPlayer")
                                                    .arg(api)));
        const auto r = checkSupport(f).abilities[0];
        EXPECT_FALSE(r.supported) << api;
        EXPECT_TRUE(r.reasons.contains(QStringLiteral("param:%1.TargetsWithDefinedController").arg(api))) << api;
    }
}

TEST(TapGoadDefinedController, OtherPlayerFormsAreNotAccepted)
{
    const auto r = checkSupport(faceWith(kAttacks, "DB$ Tap | ValidTgts$ Creature | "
                                                   "TargetsWithDefinedController$ ParentTargetedController"))
                       .abilities[0];
    EXPECT_FALSE(r.supported);
}
