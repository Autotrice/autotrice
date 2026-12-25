// ConditionDefined$ Sacrificed: read from the facts recorded when an activated ability's cost sacrificed a card.
// The support check keeps the `defined:Sacrificed` reason wherever the facts are not recorded.
// ConditionDefined$ Discarded is the same for a discard cost.

#include <gtest/gtest.h>
#include <libcockatrice/rules/alt_cast_spec.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/cost.h>
#include <libcockatrice/rules/link_condition.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{

bool refusedAsSacrificed(const QString &script)
{
    const CardScript card = CardScript::parse(script);
    const FaceSupport support = checkSupport(card.faces[0]);
    for (const AbilitySupport &entry : support.abilities) {
        if (entry.reasons.contains(QStringLiteral("defined:Sacrificed"))) {
            return true;
        }
    }
    return false;
}

QString withAbility(const QString &ability, const QString &svar = QString())
{
    return QStringLiteral("Name:Test\nTypes:Creature Test\nPT:1/1\nA:%1\n%2\n").arg(ability, svar);
}

const QString kSub = QStringLiteral("SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 2 | ConditionDefined$ "
                                    "Sacrificed | ConditionPresent$ Card.Red\n");

TEST(SacrificedGate, ParsesAsItsOwnKind)
{
    const LinkGate gate = LinkGate::parse(ScriptAbility::parse(
        QStringLiteral("DB$ GainLife | LifeAmount$ 2 | ConditionDefined$ Sacrificed | ConditionPresent$ Card.Red")));
    EXPECT_TRUE(gate.present);
    EXPECT_TRUE(gate.sacrificed);
    EXPECT_FALSE(gate.onBattlefield);
    EXPECT_TRUE(gate.isSupported()) << gate.reasons.join(",").toStdString();
    EXPECT_EQ(gate.reads.facts.bits, 0u) << "the paid cards are fixed: no earlier link changes the answer";
}

TEST(SacrificedGate, TheSixSampleCostsAreRecorded)
{
    for (const char *text :
         {"1 B Sac<1/Creature.Other/another creature>", "Sac<1/Creature>", "T Sac<1/Creature.Other/another creature>",
          "2 Sac<1/Creature>", "1 Sac<1/Creature.Other/another creature>"}) {
        const Cost cost = Cost::parse(QString::fromLatin1(text));
        int found = 0;
        for (const CostPart &part : cost.parts) {
            AltCostPick pick;
            QStringList why;
            if (part.kind == QLatin1String("Sac")) {
                ++found;
                EXPECT_TRUE(AltCostPick::fromAbilityCostPart(part, pick, why)) << text;
            }
        }
        EXPECT_EQ(found, 1) << text;
    }
}

TEST(SacrificedGate, ActivatedAbilityWithOneSacrificeIsRead)
{
    for (const char *cost : {"1 B Sac<1/Creature.Other/another creature>", "Sac<1/Creature>", "Sac<1/CARDNAME>",
                             "T Sac<1/Creature.Other/another creature>", "2 Sac<1/Creature>"}) {
        EXPECT_FALSE(refusedAsSacrificed(
            withAbility(QStringLiteral("AB$ GainLife | Cost$ %1 | LifeAmount$ 1 | SubAbility$ DBGain")
                            .arg(QString::fromLatin1(cost)),
                        kSub)))
            << cost;
    }
}

TEST(SacrificedGate, TheRootLinkOfAnActivatedAbilityIsRead)
{
    EXPECT_FALSE(refusedAsSacrificed(withAbility(QStringLiteral(
        "AB$ DealDamage | Cost$ 2 Sac<1/Creature> | ValidTgts$ Any | NumDmg$ 2 | ConditionDefined$ Sacrificed | "
        "ConditionPresent$ Card.Red"))));
}

TEST(SacrificedGate, SpellWithOneSacrificeIsRead)
{
    EXPECT_FALSE(refusedAsSacrificed(withAbility(
        QStringLiteral("SP$ GainLife | Cost$ 1 B Sac<1/Creature> | LifeAmount$ 1 | SubAbility$ DBGain"), kSub)));
}

TEST(SacrificedGate, SpellCostThatIsNotRecordedKeepsTheReason)
{
    for (const char *cost : {"1 B Sac<1/Creature> Sac<1/Land>", "1 B Discard<1/Card>", "1 B"}) {
        EXPECT_TRUE(refusedAsSacrificed(
            withAbility(QStringLiteral("SP$ GainLife | Cost$ %1 | LifeAmount$ 1 | SubAbility$ DBGain")
                            .arg(QString::fromLatin1(cost)),
                        kSub)))
            << cost;
    }
}

TEST(SacrificedGate, CostThatIsNotRecordedKeepsTheReason)
{
    for (const char *cost : {"Sac<1/Creature> Sac<1/Land>", "Sac<1/Creature> Discard<1/Card>", "Discard<1/Card>",
                             "Return<1/Creature>", "Sac<1/Creature,Artifact>", "T"}) {
        EXPECT_TRUE(refusedAsSacrificed(
            withAbility(QStringLiteral("AB$ GainLife | Cost$ %1 | LifeAmount$ 1 | SubAbility$ DBGain")
                            .arg(QString::fromLatin1(cost)),
                        kSub)))
            << cost;
    }
}

TEST(SacrificedGate, TriggerChainKeepsTheReason)
{
    EXPECT_TRUE(refusedAsSacrificed(QStringLiteral(
        "Name:Test\nTypes:Creature Test\nPT:1/1\n"
        "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigGain\n"
        "SVar:TrigGain:DB$ GainLife | LifeAmount$ 2 | ConditionDefined$ Sacrificed | ConditionPresent$ Card.Red\n")));
}

bool refusedAsDiscarded(const char *cost)
{
    const CardScript card = CardScript::parse(
        withAbility(QStringLiteral("AB$ Draw | Cost$ %1 | NumCards$ 1 | SubAbility$ DBGain").arg(QString(cost)),
                    QStringLiteral("SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 2 | ConditionDefined$ "
                                   "Discarded | ConditionPresent$ Card.Creature\n")));
    for (const AbilitySupport &entry : checkSupport(card.faces[0]).abilities) {
        if (entry.reasons.contains(QStringLiteral("defined:Discarded"))) {
            return true;
        }
    }
    return false;
}

TEST(DiscardedGate, ParsesAsItsOwnKind)
{
    const LinkGate gate = LinkGate::parse(ScriptAbility::parse(QStringLiteral(
        "DB$ GainLife | LifeAmount$ 2 | ConditionDefined$ Discarded | ConditionPresent$ Card.Creature")));
    EXPECT_TRUE(gate.discarded);
    EXPECT_TRUE(gate.isSupported()) << gate.reasons.join(",").toStdString();
    EXPECT_EQ(gate.reads.facts.bits, 0u) << "the paid cards are fixed: no earlier link changes the answer";
}

TEST(DiscardedGate, ReadOnlyWhenTheCostRecordsTheDiscard)
{
    EXPECT_FALSE(refusedAsDiscarded("T Discard<1/Card>"));
    for (const char *cost : {"T", "Sac<1/Creature>", "Discard<1/Card> Sac<1/Creature>"}) {
        EXPECT_TRUE(refusedAsDiscarded(cost)) << cost;
    }
}

} // namespace
