// LINK-FACTS-FIX: damage writes every counter kind it can change, and a selector that reads card types or colours
// says so (the server then distrusts it on a board where a static ability ties types to state). Made-up scripts.

#include <QMap>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/link_facts.h>

using namespace rules;

namespace
{
bool damageDisturbs(const QString &damageLine, const QString &selector)
{
    linkfacts::Writes writes;
    writes.add(ScriptAbility::parse(damageLine));
    linkfacts::Reads reads;
    reads.facts = linkfacts::selectorFacts(selector);
    reads.facts.bits |= linkfacts::Members;
    return linkfacts::conflicts(reads, writes);
}

const QString kDamage = QStringLiteral("DB$ DealDamage | ValidTgts$ Any | NumDmg$ 2");
} // namespace

TEST(LinkFactsCounters, DamageWritesPlusCountersBecauseWitherAnnihilatesThem)
{
    EXPECT_TRUE(damageDisturbs(kDamage, QStringLiteral("Creature.YouCtrl+counters_GE1_P1P1"))); // CR 704.5q
    EXPECT_TRUE(damageDisturbs(kDamage, QStringLiteral("Creature.YouCtrl+counters_GE1_M1M1")));
    EXPECT_TRUE(damageDisturbs(kDamage, QStringLiteral("Creature.YouCtrl+counters_GE1_LOYALTY")));
}

TEST(LinkFactsCounters, DamageWritesPoisonAndDefense)
{
    // 120.3b (poison from infect), 120.3h (defense counters on a battle).
    EXPECT_TRUE(damageDisturbs(kDamage, QStringLiteral("Permanent.YouCtrl+counters_GE1_POISON")));
    EXPECT_TRUE(damageDisturbs(kDamage, QStringLiteral("Battle.YouCtrl+counters_GE1_DEFENSE")));
    EXPECT_TRUE(damageDisturbs(QStringLiteral("DB$ DamageAll | ValidCards$ Creature | NumDmg$ 1"),
                               QStringLiteral("Battle.YouCtrl+counters_GE1_DEFENSE")));
}

TEST(LinkFactsCounters, DamageLeavesOtherCounterKindsAlone)
{
    EXPECT_FALSE(damageDisturbs(kDamage, QStringLiteral("Creature.YouCtrl+counters_GE1_CHARGE")));
    EXPECT_FALSE(damageDisturbs(kDamage, QStringLiteral("Dragon.YouCtrl")));
}

TEST(LinkFactsCounters, FightAndEachDamageWriteEverything)
{
    for (const char *line :
         {"DB$ Fight | Defined$ Self | ValidTgts$ Creature", "DB$ EachDamage | ValidCards$ Creature"}) {
        EXPECT_TRUE(damageDisturbs(QString::fromLatin1(line), QStringLiteral("Permanent.YouCtrl+counters_GE1_POISON")))
            << line;
        EXPECT_TRUE(damageDisturbs(QString::fromLatin1(line), QStringLiteral("Creature.YouCtrl+counters_GE1_P1P1")))
            << line;
    }
}

TEST(LinkFactsCounters, SelectorsNameWhetherTheyReadTypesOrColours)
{
    for (const char *typed : {"Creature.YouCtrl", "Permanent.nonLand", "Card.Red", "Artifact.YouCtrl+tapped",
                              "Creature.nonArtifact", "Land.YouCtrl", "Card.nonColorless"}) {
        EXPECT_TRUE(linkfacts::selectorFacts(QString::fromLatin1(typed)).types) << typed;
    }
    for (const char *plain : {"Dragon.YouCtrl", "Card.YouCtrl+tapped", "Card.Self", "Goblin.counters_GE1_CHARGE"}) {
        EXPECT_FALSE(linkfacts::selectorFacts(QString::fromLatin1(plain)).types) << plain;
    }
}

// T8-667: a Defined$ Remembered return only follows an exile that remembers what it moved, asks nobody, and is the
// only link that remembers.
TEST(LinkFactsCounters, RememberedTailNeedsTheGuardedLinkAloneToRemember)
{
    const ScriptAbility exile = ScriptAbility::parse(
        QStringLiteral("DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile | RememberChanged$ True"));
    const ScriptAbility back = ScriptAbility::parse(
        QStringLiteral("DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | Destination$ Battlefield"));
    EXPECT_TRUE(linkfacts::Writes::rememberedTail(exile, back));
    EXPECT_FALSE(linkfacts::Writes::rememberedTail(exile, back, true));
    EXPECT_FALSE(linkfacts::Writes::rememberedTail(
        exile, ScriptAbility::parse(
                   QStringLiteral("DB$ ChangeZone | Defined$ Remembered | Origin$ Battlefield | Destination$ Exile"))));
    EXPECT_FALSE(linkfacts::Writes::rememberedTail(
        ScriptAbility::parse(QStringLiteral("DB$ ChangeZone | Origin$ Library | Destination$ Exile | Hidden$ True | "
                                            "ChangeType$ Card | RememberChanged$ True")),
        back));
}

// DungeonsCompleted$ is read as the Game fact: a Venture, a TakeInitiative or an unknown effect (all write everything)
// still conflict with it, while an ordinary earlier link does not.
TEST(LinkFactsCounters, DungeonsCompletedConflictsWithVentureButNotOrdinaryLinks)
{
    linkfacts::Reads reads;
    ASSERT_TRUE(linkfacts::svarReads(QStringLiteral("DungeonsCompleted$Amount"), reads));
    for (const char *line : {"DB$ Venture | Dungeon$ Undercity", "DB$ TakeInitiative", "DB$ SomethingUnknownToTheTable"}) {
        linkfacts::Writes writes;
        writes.add(ScriptAbility::parse(QString::fromLatin1(line)));
        EXPECT_TRUE(linkfacts::conflicts(reads, writes)) << line;
    }
    linkfacts::Writes draw;
    draw.add(ScriptAbility::parse(QStringLiteral("DB$ Draw | NumCards$ 1")));
    EXPECT_FALSE(linkfacts::conflicts(reads, draw));
}
