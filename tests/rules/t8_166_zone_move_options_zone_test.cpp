// ZONE-MOVE-OPTIONS: `Zone$` is one zone-word option shared by every variant that reads cards out of a zone. The
// reader is ZoneMoveSpec's (zone_move_spec.h): a Forge zone word maps to the server's zone name. RepeatEach reads it
// for its RepeatCards pool (a comma list scans each zone, as Scythe Specter's discard loop does) and for a
// DefinedCards loop, whose cards an earlier link remembered from those zones.
// Scripts are made-up cards unless they are the real card quoted from Forge.

#include <QMap>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/repeat_each.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/zone_move_spec.h>

using namespace rules;

namespace
{

RepeatEachPlan planFor(const QString &header, const QMap<QString, QString> &svars = {})
{
    QMap<QString, QString> all{{QStringLiteral("DBA"), QStringLiteral("DB$ Draw | Defined$ You | NumCards$ 1")}};
    for (auto it = svars.cbegin(); it != svars.cend(); ++it) {
        all.insert(it.key(), it.value());
    }
    return RepeatEachPlan::parse(
        ScriptAbility::parse(QStringLiteral("DB$ RepeatEach | %1 | RepeatSubAbility$ DBA").arg(header)), all);
}

bool reasonContains(const QStringList &reasons, const QString &part)
{
    for (const QString &reason : reasons) {
        if (reason.contains(part)) {
            return true;
        }
    }
    return false;
}

FaceSupport supportOf(const QString &text)
{
    return checkSupport(CardScript::parse(text).faces[0]);
}

// The real script (forge-gui/res/cardsfolder/s/scythe_specter.txt).
const char *kScytheSpecter = R"(Name:Scythe Specter
ManaCost:4 B B
Types:Creature Specter
PT:4/4
K:Flying
T:Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | CombatDamage$ True | Execute$ TrigDiscard | TriggerZones$ Battlefield | TriggerDescription$ Whenever CARDNAME deals combat damage to a player, each opponent discards a card. Each player who discarded a card with the highest mana value among cards discarded this way loses life equal to that mana value.
SVar:TrigDiscard:DB$ Discard | Mode$ TgtChoose | NumCards$ 1 | Defined$ Player.Opponent | RememberDiscarded$ True | SubAbility$ DBRepeatLoseLife
SVar:DBRepeatLoseLife:DB$ RepeatEach | UseImprinted$ True | RepeatCards$ Card.greatestRememberedCMC | Zone$ Battlefield,Graveyard,Exile,Library,Hand | RepeatSubAbility$ DBLoseLife | SubAbility$ DBCleanup
SVar:DBLoseLife:DB$ LoseLife | LifeAmount$ X | Defined$ ImprintedController
SVar:X:Imprinted$CardManaCost
SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True
)";

} // namespace

TEST(T8ZoneMoveOptionsZone, ZoneWordsMapToServerZoneNames)
{
    // One shared reader: the Forge word to the server's zone name (ZoneNames).
    EXPECT_EQ(ZoneMoveSpec::serverZoneName(QStringLiteral("Battlefield")), QStringLiteral("table"));
    EXPECT_EQ(ZoneMoveSpec::serverZoneName(QStringLiteral("Graveyard")), QStringLiteral("grave"));
    EXPECT_EQ(ZoneMoveSpec::serverZoneName(QStringLiteral("Exile")), QStringLiteral("rfg"));
    EXPECT_EQ(ZoneMoveSpec::serverZoneName(QStringLiteral("Library")), QStringLiteral("deck"));
    EXPECT_EQ(ZoneMoveSpec::serverZoneName(QStringLiteral("Hand")), QStringLiteral("hand"));
    EXPECT_TRUE(ZoneMoveSpec::serverZoneName(QStringLiteral("Ante")).isEmpty());
    EXPECT_TRUE(ZoneMoveSpec::serverZoneName(QStringLiteral("All")).isEmpty());
    EXPECT_TRUE(ZoneMoveSpec::serverZoneName(QStringLiteral("Nonsense")).isEmpty());

    QStringList zones;
    EXPECT_TRUE(ZoneMoveSpec::serverZoneNames(QStringLiteral("Battlefield,Graveyard"), zones));
    EXPECT_EQ(zones, (QStringList{QStringLiteral("table"), QStringLiteral("grave")}));
    EXPECT_FALSE(ZoneMoveSpec::serverZoneNames(QStringLiteral("Battlefield,Ante"), zones));
}

TEST(T8ZoneMoveOptionsZone, RepeatCardsReadsSeveralZones)
{
    // Scythe Specter's shape: the discarded card is looked for in every zone.
    const RepeatEachPlan plan = planFor(
        QStringLiteral("RepeatCards$ Card.greatestRememberedCMC | Zone$ Battlefield,Graveyard,Exile,Library,Hand"));
    EXPECT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
    EXPECT_EQ(plan.zones, (QStringList{QStringLiteral("table"), QStringLiteral("grave"), QStringLiteral("rfg"),
                                       QStringLiteral("deck"), QStringLiteral("hand")}));
    // #2586: the pool is the set an earlier link of the resolve remembers, so the resolver reads it there.
    EXPECT_TRUE(plan.deferred);
    EXPECT_TRUE(plan.fromRemembered);
    // A pool the board answers is still read when the chain is expanded.
    const RepeatEachPlan board = planFor(QStringLiteral("RepeatCards$ Creature | Zone$ Battlefield,Graveyard"));
    EXPECT_TRUE(board.isSupported()) << board.reasons.join(",").toStdString();
    EXPECT_FALSE(board.deferred);
}

TEST(T8ZoneMoveOptionsZone, RepeatCardsOnTheMemoryNeedsEveryZone)
{
    // #2586: the loop is planned before the remembered cards move, so whether one ends up in the zones named can't be
    // answered unless every zone is.
    const QString memory = QStringLiteral("param:RepeatEach.RepeatCards:memory");
    const QString everywhere = QStringLiteral("Zone$ Battlefield,Graveyard,Exile,Library,Hand");
    for (const char *header :
         {"RepeatCards$ Card.greatestRememberedCMC", "RepeatCards$ Card.greatestRememberedCMC | Zone$ Graveyard",
          "RepeatCards$ Card.IsRemembered | Zone$ Hand", "RepeatCards$ Card.IsRemembered+nonLand | Zone$ Exile"}) {
        EXPECT_EQ(planFor(QString::fromLatin1(header)).reasons, QStringList{memory}) << header;
    }
    // Nothing answers these for a loop's pool, whatever the zones.
    for (const char *valid :
         {"Card.!IsRemembered", "Card.IsImprinted", "Card.ChosenCard", "Card.IsRemembered,Creature"}) {
        EXPECT_EQ(planFor(QStringLiteral("RepeatCards$ %1 | %2").arg(QLatin1String(valid), everywhere)).reasons,
                  QStringList{memory})
            << valid;
    }
    const RepeatEachPlan all = planFor(QStringLiteral("RepeatCards$ Card.IsRemembered+nonLand | ") + everywhere);
    EXPECT_TRUE(all.isSupported()) << all.reasons.join(",").toStdString();
    EXPECT_TRUE(all.fromRemembered);
}

TEST(T8ZoneMoveOptionsZone, RepeatCardsUnknownZoneWordStaysManual)
{
    const RepeatEachPlan plan = planFor(QStringLiteral("RepeatCards$ Creature | Zone$ Ante"));
    EXPECT_FALSE(plan.isSupported());
    EXPECT_TRUE(reasonContains(plan.reasons, QStringLiteral("param:RepeatEach.Zone:Ante")))
        << plan.reasons.join(",").toStdString();
}

TEST(T8ZoneMoveOptionsZone, DefinedCardsReadsItsZone)
{
    // Where the remembered cards are: the loop runs on the remembered set, so the zone is only named.
    const RepeatEachPlan plan = planFor(QStringLiteral("DefinedCards$ Remembered | Zone$ Graveyard"));
    EXPECT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
    EXPECT_EQ(plan.zones, QStringList{QStringLiteral("grave")});
    const RepeatEachPlan unknown = planFor(QStringLiteral("DefinedCards$ Remembered | Zone$ Nonsense"));
    EXPECT_FALSE(unknown.isSupported());
    EXPECT_TRUE(reasonContains(unknown.reasons, QStringLiteral("param:RepeatEach.Zone:Nonsense")))
        << unknown.reasons.join(",").toStdString();
}

TEST(T8ZoneMoveOptionsZone, ScytheSpecterIsSupported)
{
    const FaceSupport support = supportOf(QString::fromLatin1(kScytheSpecter));
    EXPECT_FALSE(support.vetoed) << support.vetoReasons.join(",").toStdString();
    ASSERT_FALSE(support.abilities.isEmpty());
    for (const AbilitySupport &ability : support.abilities) {
        EXPECT_TRUE(ability.supported) << ability.reasons.join(",").toStdString();
    }
}
