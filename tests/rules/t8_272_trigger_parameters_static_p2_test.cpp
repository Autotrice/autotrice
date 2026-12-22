// T8-272 (part 2 of 3): Trigger parameters: Static. A `Static$ True` trigger resolves inside its event, without the
// stack, when its chain asks nothing. Part 2 covers the Blocks, ChangesZone, Countered and Destroyed events (the
// CounterRemovedOnce and DamageDone events already run) and the memory forms their lines use (Cathedral Membrane,
// Summoning Trap, Cobra Trap, Herald of Vengeance). Made-up cards unless a real card's line is quoted.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_spec.h>

using namespace rules;

namespace
{

/// The support reasons of the one trigger on a face with the given SVars, each written `Name:DB$ Api | ...`.
QStringList reasonsFor(const QString &line, const QStringList &svars)
{
    CardFace face;
    face.triggers.append(ScriptAbility::parse(line));
    for (const QString &svar : svars) {
        const qsizetype colon = svar.indexOf(QLatin1Char(':'));
        face.svars.insert(svar.left(colon), svar.mid(colon + 1));
    }
    const FaceSupport support = checkSupport(face);
    return support.abilities.isEmpty() ? QStringList{"none"} : support.abilities[0].reasons;
}

bool runsStatic(const QString &line)
{
    return TriggerSpec::parse(ScriptAbility::parse(line)).staticRuns;
}

const QString kStaticReason = QStringLiteral("trigger-param:%1.Static");

QString staticReason(const QString &mode)
{
    return kStaticReason.arg(mode);
}

// Cathedral Membrane, verbatim shape: blocked this combat, remember the creatures for the dies line.
const QString kBlocks = QStringLiteral("Mode$ Blocks | ValidCard$ Card.Self | Execute$ TrigRem | Secondary$ True | "
                                       "TriggerZones$ Battlefield | Static$ True");
const QStringList kBlocksChain{
    QStringLiteral("TrigRem:DB$ Cleanup | ClearRemembered$ True | SubAbility$ DBRem"),
    QStringLiteral("DBRem:DB$ Bookkeeping | RememberObjects$ Valid Creature.blockedBySource")};

// Summoning Trap / Cobra Trap, verbatim shape: remember the card the event is about.
const QString kCountered = QStringLiteral("Mode$ Countered | ValidCause$ SpellAbility.OppCtrl | ValidSA$ "
                                          "Spell.Creature+wasCastByYou | Execute$ TrackValidCounters | Static$ True");
const QStringList kRememberTriggeredCard{
    QStringLiteral("TrackValidCounters:DB$ Bookkeeping | RememberObjects$ TriggeredCard")};

const QString kDestroyed = QStringLiteral("Mode$ Destroyed | ValidCauser$ Player.Opponent | ValidCard$ "
                                          "Permanent.nonCreature+YouCtrl | Execute$ TrackValidDestroy | Static$ True");

// A ChangesZone line whose chain writes the entering card into the face's memory.
const QString kChangesZone = QStringLiteral("Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ "
                                            "Card.Self | Static$ True | Execute$ TrigImprint");
const QStringList kImprintTriggeredCard{QStringLiteral("TrigImprint:DB$ Bookkeeping | ImprintCards$ TriggeredCard")};

// Ulamog's Despoiler, verbatim shape: the "as enters" choice pays a cost.
const QString kChangesZoneCost = QStringLiteral("Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | "
                                                "ValidCard$ Card.Self | Static$ True | Execute$ TrigPutCounters");
const QStringList kCostChain{
    QStringLiteral("TrigPutCounters:AB$ PutCounter | Cost$ ExiledMoveToGrave<2/Card.OppOwn/card an opponent owns> | "
                   "Defined$ Self | CounterType$ P1P1 | CounterNum$ 4")};

// Herald of Vengeance, verbatim shape: the source of the damage is imprinted for the ETB line.
const QString kDamageDone = QStringLiteral("Mode$ DamageDone | ValidSource$ Permanent | ValidTarget$ You | Static$ "
                                           "True | Execute$ TrigRemember");
const QStringList kImprintTriggeredSource{
    QStringLiteral("TrigRemember:DB$ Bookkeeping | ImprintCards$ TriggeredSource")};

// Gollum, Obsessed Stalker, verbatim shape: the damage note is an Effect owned by the damaged player.
const QString kGollum = QStringLiteral("Mode$ DamageDone | CombatDamage$ True | ValidSource$ Card.namedGollum; "
                                       "Obsessed Stalker | ValidTarget$ Player | Static$ True | Execute$ NoteDamaged");
const QStringList kEffectOwnerChain{
    QStringLiteral("NoteDamaged:DB$ Effect | Name$ Damaged by Gollum, Obsessed Stalker | Duration$ Permanent | "
                   "EffectOwner$ TriggeredTarget | Unique$ True")};

// B.O.B. (Bevy of Beebles), verbatim shape: the sacrifice picks which Beeble.
const QString kCounterRemovedOnce =
    QStringLiteral("Mode$ CounterRemovedOnce | ValidCard$ Card.Self | TriggerZones$ "
                   "Battlefield | CounterType$ LOYALTY | CheckSVar$ Beeb | SVarCompare$ "
                   "GTLoy | Execute$ TrigSac | Static$ True");
const QStringList kSacrificeChain{QStringLiteral("TrigSac:DB$ Sacrifice | Amount$ Amt | SacValid$ Beeble")};

} // namespace

TEST(T8_272TriggerParametersStaticP2, BlocksRemembersBlockedCreatures)
{
    EXPECT_TRUE(runsStatic(kBlocks));
    const QStringList reasons = reasonsFor(kBlocks, kBlocksChain);
    EXPECT_EQ(reasons, QStringList{}) << reasons.join(",").toStdString();
}

TEST(T8_272TriggerParametersStaticP2, BlocksCleanupOnlyChainRuns)
{
    const QStringList reasons =
        reasonsFor(QStringLiteral("Mode$ Blocks | ValidCard$ Card.Self | Execute$ DBCleanup | Static$ True"),
                   {QStringLiteral("DBCleanup:DB$ Cleanup | ClearRemembered$ True")});
    EXPECT_EQ(reasons, QStringList{}) << reasons.join(",").toStdString();
}

TEST(T8_272TriggerParametersStaticP2, BlocksTargetingChainStaysManual)
{
    const QStringList reasons = reasonsFor(kBlocks, {QStringLiteral("TrigRem:DB$ Pump | ValidTgts$ Creature")});
    EXPECT_TRUE(reasons.contains(staticReason(QStringLiteral("Blocks")))) << reasons.join(",").toStdString();
}

TEST(T8_272TriggerParametersStaticP2, CounteredRemembersTriggeredCard)
{
    EXPECT_TRUE(runsStatic(kCountered));
    const QStringList reasons = reasonsFor(kCountered, kRememberTriggeredCard);
    EXPECT_EQ(reasons, QStringList{}) << reasons.join(",").toStdString();
}

TEST(T8_272TriggerParametersStaticP2, CounteredAskingChainStaysManual)
{
    const QStringList reasons =
        reasonsFor(kCountered, {QStringLiteral("TrackValidCounters:DB$ Sacrifice | SacValid$ Creature")});
    EXPECT_TRUE(reasons.contains(staticReason(QStringLiteral("Countered")))) << reasons.join(",").toStdString();
}

TEST(T8_272TriggerParametersStaticP2, DestroyedRemembersTriggeredCard)
{
    EXPECT_TRUE(runsStatic(kDestroyed));
    const QStringList reasons = reasonsFor(kDestroyed, kRememberTriggeredCard);
    // ValidCauser$ stays manual, but the Static reason is taken back.
    EXPECT_FALSE(reasons.contains(staticReason(QStringLiteral("Destroyed")))) << reasons.join(",").toStdString();
}

TEST(T8_272TriggerParametersStaticP2, ChangesZoneImprintsTriggeredCard)
{
    EXPECT_TRUE(runsStatic(kChangesZone));
    const QStringList reasons = reasonsFor(kChangesZone, kImprintTriggeredCard);
    EXPECT_EQ(reasons, QStringList{}) << reasons.join(",").toStdString();
}

TEST(T8_272TriggerParametersStaticP2, ChangesZoneCostChainStaysManual)
{
    // Ulamog's Despoiler: "you may put two cards ... If you do" pays a cost, so the run has nobody to ask.
    const QStringList reasons = reasonsFor(kChangesZoneCost, kCostChain);
    EXPECT_TRUE(reasons.contains(staticReason(QStringLiteral("ChangesZone")))) << reasons.join(",").toStdString();
}

TEST(T8_272TriggerParametersStaticP2, DamageDoneImprintsTriggeredSource)
{
    EXPECT_TRUE(runsStatic(kDamageDone));
    const QStringList reasons = reasonsFor(kDamageDone, kImprintTriggeredSource);
    EXPECT_EQ(reasons, QStringList{}) << reasons.join(",").toStdString();
}

TEST(T8_272TriggerParametersStaticP2, DamageDoneEffectOwnerStaysManual)
{
    const QStringList reasons = reasonsFor(kGollum, kEffectOwnerChain);
    EXPECT_TRUE(reasons.contains(staticReason(QStringLiteral("DamageDone")))) << reasons.join(",").toStdString();
}

TEST(T8_272TriggerParametersStaticP2, CounterRemovedOnceSacrificeStaysManual)
{
    // SacValid$ lets the player pick which Beeble: a static run has nobody to ask.
    const QStringList reasons = reasonsFor(kCounterRemovedOnce, kSacrificeChain);
    EXPECT_TRUE(reasons.contains(staticReason(QStringLiteral("CounterRemovedOnce"))))
        << reasons.join(",").toStdString();
}

TEST(T8_272TriggerParametersStaticP2, CounterRemovedOnceBookkeepingRuns)
{
    const QStringList reasons =
        reasonsFor(QStringLiteral("Mode$ CounterRemovedOnce | ValidCard$ Card.Self | Execute$ DBNote | Static$ True"),
                   {QStringLiteral("DBNote:DB$ Bookkeeping | RememberObjects$ TriggeredCard")});
    EXPECT_EQ(reasons, QStringList{}) << reasons.join(",").toStdString();
}
