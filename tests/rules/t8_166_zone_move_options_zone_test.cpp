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

/// An earlier link that remembers cards and leads to the loop of planFor() (named DBLoop).
QMap<QString, QString> after(const QString &producer, const QString &header)
{
    return {{QStringLiteral("DBFirst"), producer + QStringLiteral(" | SubAbility$ DBLoop")},
            {QStringLiteral("DBLoop"), QStringLiteral("DB$ RepeatEach | %1 | RepeatSubAbility$ DBA").arg(header)}};
}

const QString kDiscard = QStringLiteral("DB$ Discard | Mode$ TgtChoose | NumCards$ 1 | RememberDiscarded$ True");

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
    const QString header =
        QStringLiteral("RepeatCards$ Card.greatestRememberedCMC | Zone$ Battlefield,Graveyard,Exile,Library,Hand");
    const RepeatEachPlan plan = planFor(header, after(kDiscard, header));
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

TEST(T8ZoneMoveOptionsZone, RepeatCardsOnTheMemoryNeedsADiscardAndEveryZone)
{
    // #2586: the loop is planned before the remembered cards move, so whether one ends up in the zones named can't be
    // answered unless every zone is.
    const QStringList memory{QStringLiteral("param:RepeatEach.RepeatCards:memory")};
    const QString everywhere = QStringLiteral(" | Zone$ Battlefield,Graveyard,Exile,Library,Hand");
    const auto reasons = [](const QString &producer, const QString &header) {
        return planFor(header, after(producer, header)).reasons;
    };
    for (const char *header :
         {"RepeatCards$ Card.greatestRememberedCMC", "RepeatCards$ Card.greatestRememberedCMC | Zone$ Graveyard",
          "RepeatCards$ Card.IsRemembered | Zone$ Hand", "RepeatCards$ Card.IsRemembered+nonLand | Zone$ Exile"}) {
        EXPECT_EQ(reasons(kDiscard, QString::fromLatin1(header)), memory) << header;
    }
    // Nothing answers these for a loop's pool, whatever the zones.
    for (const char *valid : {"Card.!IsRemembered", "Card.IsImprinted", "Card.IsRemembered,Creature",
                              "Card.IsRemembered+inZoneGraveyard"}) {
        EXPECT_EQ(reasons(kDiscard, QStringLiteral("RepeatCards$ ") + QLatin1String(valid) + everywhere), memory)
            << valid;
    }
    // Sylvan Library: a pool of exactly the chosen cards is the deferred `DefinedCards$ ChosenCard` loop.
    const RepeatEachPlan chosen = planFor(QStringLiteral("RepeatCards$ Card.ChosenCard | Zone$ Hand"));
    EXPECT_TRUE(chosen.deferred && chosen.fromChosen) << chosen.reasons.join(",").toStdString();
    const QString all = QStringLiteral("RepeatCards$ Card.IsRemembered+nonLand") + everywhere;
    EXPECT_EQ(reasons(kDiscard, all), QStringList{});
    // The resolver can only tell whose card it is for a planned discard.
    for (const char *producer : {"DB$ Sacrifice | SacValid$ Creature | RememberSacrificed$ True",
                                 "DB$ DestroyAll | ValidCards$ Creature | RememberDestroyed$ True",
                                 "DB$ Draw | RememberDrawn$ True", "DB$ GainLife | LifeAmount$ 1"}) {
        EXPECT_EQ(reasons(QString::fromLatin1(producer), all), memory) << producer;
    }
    EXPECT_EQ(planFor(all).reasons, memory) << "no earlier link at all";
}

/// The plan of the RepeatEach named DBRepeat in @p text.
static RepeatEachPlan loopOf(const char *text)
{
    const CardFace face = CardScript::parse(QString::fromLatin1(text)).faces[0];
    return RepeatEachPlan::parse(ScriptAbility::parse(face.svars.value(QStringLiteral("DBRepeat"))), face.svars);
}

TEST(T8ZoneMoveOptionsZone, MohiamsLoopOverTheCardsItExilesStaysManual)
{
    // The real loop (upcoming/mohiam_imperial_truthsayer.txt): it looks in exile before the Dig has put a card there,
    // so it would run no pass at all. ClearRemembered$ doesn't make it readable (#2605).
    const RepeatEachPlan plan = loopOf(R"(Name:Mohiam, Imperial Truthsayer
Types:Legendary Creature Human Advisor
SVar:TrigExile:DB$ Dig | DigNum$ 1 | ChangeNum$ All | ValidTgts$ Player | TargetMin$ 2 | TargetMax$ 2 | DestinationZone$ Exile | RememberChanged$ True | SubAbility$ DBRepeat
SVar:DBRepeat:DB$ RepeatEach | RepeatCards$ Card.IsRemembered+nonLand | Zone$ Exile | ClearRemembered$ True | RepeatSubAbility$ DBLoseLife
SVar:DBLoseLife:DB$ LoseLife | LifeAmount$ X | Defined$ RememberedOwner | SubAbility$ DBPlot
SVar:DBPlot:DB$ AlterAttribute | Defined$ Remembered | Attributes$ Plotted
SVar:X:Remembered$CardManaCost
)");
    EXPECT_FALSE(plan.deferred);
    EXPECT_FALSE(plan.clearRemembered);
    EXPECT_FALSE(plan.clearRememberedBeforePasses);
    EXPECT_TRUE(plan.reasons.contains(QStringLiteral("param:RepeatEach.RepeatCards:memory")));
    EXPECT_TRUE(plan.reasons.contains(QStringLiteral("param:RepeatEach.ClearRemembered")));
}

TEST(T8ZoneMoveOptionsZone, ThePartingOfTheWaysLoopOverTheCardsItExilesStaysManual)
{
    // The real loop of chapter I (t/the_parting_of_the_ways.txt), the same way.
    const RepeatEachPlan plan = loopOf(R"(Name:The Parting of the Ways
Types:Enchantment Saga
K:Chapter:3:DBDig,DBTimeTravel,DBDestroy
SVar:DBDig:DB$ Dig | DigNum$ 5 | ChangeNum$ All | ChangeValid$ Card | DestinationZone$ Exile | RememberChanged$ True | SubAbility$ DBRepeat
SVar:DBRepeat:DB$ RepeatEach | RepeatCards$ Card.IsRemembered+nonLand | Zone$ Exile | ClearRemembered$ True | RepeatSubAbility$ DBPutCounter
SVar:DBPutCounter:DB$ PutCounter | Defined$ Remembered | CounterType$ TIME | CounterNum$ X | SubAbility$ GiveSuspend
SVar:GiveSuspend:DB$ PumpAll | ValidCards$ Card.IsRemembered+withoutSuspend | KW$ Suspend | PumpZone$ Exile | Duration$ Permanent
SVar:X:Remembered$CardManaCost
)");
    EXPECT_FALSE(plan.deferred);
    EXPECT_FALSE(plan.clearRemembered);
    EXPECT_FALSE(plan.clearRememberedBeforePasses);
    EXPECT_TRUE(plan.reasons.contains(QStringLiteral("param:RepeatEach.RepeatCards:memory")));
    EXPECT_TRUE(plan.reasons.contains(QStringLiteral("param:RepeatEach.ClearRemembered")));
}

TEST(T8ZoneMoveOptionsZone, CreepingDreadsLoopAfterForgettingACardStaysManual)
{
    // The real chain (c/creeping_dread.txt): the resolver refuses a loop over a set an earlier link took a card out of.
    const RepeatEachPlan plan = loopOf(R"(Name:Creeping Dread
Types:Enchantment
SVar:TrigDiscard:DB$ Discard | Defined$ Player | NumCards$ 1 | Mode$ TgtChoose | RememberDiscarded$ True | SubAbility$ DBImprint
SVar:DBImprint:DB$ Bookkeeping | ImprintCards$ ValidAll Card.IsRemembered+YouCtrl | SubAbility$ DBForget
SVar:DBForget:DB$ Bookkeeping | ForgetObjects$ Imprinted | SubAbility$ DBRepeat
SVar:DBRepeat:DB$ RepeatEach | DefinedCards$ Remembered | ClearRemembered$ True | RepeatSubAbility$ DBDmg | SubAbility$ DBCleanup
SVar:DBDmg:DB$ LoseLife | Defined$ RememberedController | LifeAmount$ 3 | ConditionDefined$ Remembered | ConditionPresent$ Card.sharesCardTypeWith Imprinted+OppOwn
SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True | ClearImprinted$ True
)");
    EXPECT_FALSE(plan.clearRemembered);
    EXPECT_FALSE(plan.clearRememberedBeforePasses);
    EXPECT_TRUE(plan.reasons.contains(QStringLiteral("param:RepeatEach.ClearRemembered")));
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
