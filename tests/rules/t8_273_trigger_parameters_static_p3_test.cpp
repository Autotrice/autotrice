// T8-273 (part 3 of 3): Trigger parameters: Static. A `Static$ True` trigger resolves inside its event, without the
// stack, when its chain asks nothing. Part 3 covers the AbilityCast, Attached, Attacks and BecomeMonarch events
// (Vodalian War Machine, Metamorphic Alteration, Territorial Hellkite, Palace Jailer). Always stays manual: it is a
// state trigger whose condition is checked again after a run, so a chain that leaves it true would run per command
// (Temporal Aperture, Miss Highwater). Made-up cards unless a real card's line is quoted.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_spec.h>

using namespace rules;

namespace
{

CardFace faceWith(const QStringList &svars)
{
    CardFace face;
    for (const QString &svar : svars) {
        const qsizetype colon = svar.indexOf(QLatin1Char(':'));
        face.svars.insert(svar.left(colon), svar.mid(colon + 1));
    }
    return face;
}

/// The support reasons of the one printed trigger on a face with the given SVars.
QStringList reasonsFor(const QString &line, const QStringList &svars)
{
    CardFace face = faceWith(svars);
    face.triggers.append(ScriptAbility::parse(line));
    const FaceSupport support = checkSupport(face);
    return support.abilities.isEmpty() ? QStringList{"none"} : support.abilities[0].reasons;
}

/// The support reasons of the one trigger an Effect hosts (its line lives in the Effect's SVars).
QStringList effectReasonsFor(const QString &line, const QStringList &svars, bool remembers)
{
    return checkEffectTriggerLine(faceWith(svars), ScriptAbility::parse(line), remembers);
}

bool runsStatic(const QString &line)
{
    return TriggerSpec::parse(ScriptAbility::parse(line)).staticRuns;
}

QString staticReason(const QString &mode)
{
    return QStringLiteral("trigger-param:%1.Static").arg(mode);
}

// Vodalian War Machine, verbatim: the tapped Merfolk are remembered for the dies line.
const QString kAbilityCast =
    QStringLiteral("Mode$ AbilityCast | ValidCard$ Card.Self | Static$ True | Execute$ TrigStore");
const QStringList kStoreTappedSpellAbility{
    QStringLiteral("TrigStore:DB$ Bookkeeping | RememberObjects$ TriggeredSpellAbility>TappedCards")};

// Temporal Aperture, verbatim: the top card is no longer the remembered one.
const QString kAlwaysPresent = QStringLiteral("Mode$ Always | TriggerZones$ Command | IsPresent$ "
                                              "Card.TopLibrary+YouCtrl+!IsRemembered | PresentZone$ Library | "
                                              "Execute$ ExileEffect | Static$ True");
const QStringList kApertureChain{
    QStringLiteral("ExileEffect:DB$ ChangeZone | Defined$ Self | ConditionCheckSVar$ Resolved | "
                   "ConditionSVarCompare$ EQ2 | Origin$ Command | Destination$ Exile"),
    QStringLiteral("Resolved:Count$ResolvedThisTurn")};

// Miss Highwater, verbatim: the Effect ends once the remembered player has no contract counter.
const QString kAlwaysDefined = QStringLiteral("Mode$ Always | TriggerZones$ Battlefield | CheckDefinedPlayer$ "
                                              "Player.IsRemembered+counters_EQ0_Contract | Execute$ RemoveEffect | "
                                              "Static$ True");
const QStringList kHighwaterChain{
    QStringLiteral("RemoveEffect:DB$ ChangeZone | Origin$ Command | Destination$ Exile | Defined$ Self")};

// Metamorphic Alteration, verbatim: the enchanted creature copies the chosen one until it unattaches.
const QString kAttached = QStringLiteral("Mode$ Attached | ValidSource$ Card.Self | Static$ True | Execute$ DBClone");
const QStringList kCloneEnchanted{
    QStringLiteral("DBClone:DB$ Clone | Defined$ ChosenCard | CloneTarget$ Enchanted | Duration$ UntilUnattached")};

// Territorial Hellkite, verbatim: the defending player is remembered for the next combat's choose.
const QString kAttacks = QStringLiteral("Mode$ Attacks | ValidCard$ Card.Self | Execute$ TrigClearRem | Static$ True");
const QStringList kAttacksChain{
    QStringLiteral("TrigClearRem:DB$ Cleanup | ClearRemembered$ True | SubAbility$ TrigRemember"),
    QStringLiteral("TrigRemember:DB$ Bookkeeping | RememberObjects$ TriggeredDefendingPlayer")};

// Palace Jailer, verbatim: the exiled creature comes back when an opponent becomes the monarch.
const QString kBecomeMonarch = QStringLiteral("Mode$ BecomeMonarch | ValidPlayer$ Player.OpponentOf Remembered | "
                                              "Execute$ TrigReturn | TriggerZones$ Command | Static$ True");
const QStringList kPalaceJailerChain{
    QStringLiteral("TrigReturn:DB$ ChangeZoneAll | Origin$ Exile | Destination$ Battlefield | ChangeType$ "
                   "Card.IsRemembered | SubAbility$ ExileSelf"),
    QStringLiteral("ExileSelf:DB$ ChangeZone | Origin$ Command | Destination$ Exile | Defined$ Self")};

} // namespace

TEST(T8_273TriggerParametersStaticP3, AbilityCastBookkeepingRuns)
{
    const QString line =
        QStringLiteral("Mode$ AbilityCast | ValidCard$ Card.Self | Static$ True | Execute$ TrigRemember");
    EXPECT_TRUE(runsStatic(line));
    const QStringList reasons =
        reasonsFor(line, {QStringLiteral("TrigRemember:DB$ Bookkeeping | RememberObjects$ TriggeredCard")});
    EXPECT_EQ(reasons, QStringList{}) << reasons.join(",").toStdString();
}

TEST(T8_273TriggerParametersStaticP3, AbilityCastTappedSpellAbilityStaysManual)
{
    // Vodalian War Machine: `TriggeredSpellAbility>TappedCards` is a list-property form the Defined$ reader does
    // not know, so the Bookkeeping link has nothing it can remember.
    EXPECT_TRUE(runsStatic(kAbilityCast));
    const QStringList reasons = reasonsFor(kAbilityCast, kStoreTappedSpellAbility);
    EXPECT_TRUE(reasons.contains(staticReason(QStringLiteral("AbilityCast")))) << reasons.join(",").toStdString();
}

TEST(T8_273TriggerParametersStaticP3, AlwaysStateTriggerStaysManual)
{
    // A state trigger's condition is checked again after the run, so a static run that leaves it true would run once
    // per command: it stays manual.
    const QString line = QStringLiteral("Mode$ Always | IsPresent$ Creature.YouCtrl | Static$ True | Execute$ DBDraw");
    EXPECT_FALSE(runsStatic(line));
    const QStringList reasons = reasonsFor(line, {QStringLiteral("DBDraw:DB$ Draw")});
    EXPECT_TRUE(reasons.contains(staticReason(QStringLiteral("Always")))) << reasons.join(",").toStdString();
}

TEST(T8_273TriggerParametersStaticP3, AlwaysLibraryGateStaysManual)
{
    // Temporal Aperture: a state trigger, and the gate counts your library, which the board never lists.
    EXPECT_FALSE(runsStatic(kAlwaysPresent));
    const QStringList reasons = effectReasonsFor(kAlwaysPresent, kApertureChain, true);
    EXPECT_TRUE(reasons.contains(staticReason(QStringLiteral("Always")))) << reasons.join(",").toStdString();
    EXPECT_TRUE(reasons.contains(QStringLiteral("zone:Library"))) << reasons.join(",").toStdString();
}

TEST(T8_273TriggerParametersStaticP3, AlwaysDefinedPlayerStaysManual)
{
    // Miss Highwater: a state trigger, and CheckDefinedPlayer$ names a counter count, not a designation the server
    // tracks.
    EXPECT_FALSE(runsStatic(kAlwaysDefined));
    const QStringList reasons = effectReasonsFor(kAlwaysDefined, kHighwaterChain, false);
    EXPECT_TRUE(reasons.contains(staticReason(QStringLiteral("Always")))) << reasons.join(",").toStdString();
    EXPECT_TRUE(reasons.contains(QStringLiteral("trigger-param:Always.CheckDefinedPlayer")))
        << reasons.join(",").toStdString();
}

TEST(T8_273TriggerParametersStaticP3, AttachedBookkeepingRuns)
{
    const QString line =
        QStringLiteral("Mode$ Attached | ValidSource$ Card.Self | Static$ True | Execute$ TrigRemember");
    EXPECT_TRUE(runsStatic(line));
    const QStringList reasons =
        reasonsFor(line, {QStringLiteral("TrigRemember:DB$ Bookkeeping | RememberObjects$ TriggeredCard")});
    EXPECT_EQ(reasons, QStringList{}) << reasons.join(",").toStdString();
}

TEST(T8_273TriggerParametersStaticP3, AttachedCloneUntilUnattachedIsReadNow)
{
    // Metamorphic Alteration: a Clone lasting UntilUnattached is a duration the copy handler reverts now (T8-506,
    // Server_Game::endSourceTempCopies); the card still waits for its ChooseCard replacement (t8-411).
    EXPECT_TRUE(runsStatic(kAttached));
    const QStringList reasons = reasonsFor(kAttached, kCloneEnchanted);
    EXPECT_FALSE(reasons.contains(QStringLiteral("duration:UntilUnattached"))) << reasons.join(",").toStdString();
    EXPECT_FALSE(reasons.contains(QStringLiteral("duration:Clone"))) << reasons.join(",").toStdString();
}

TEST(T8_273TriggerParametersStaticP3, AttacksRemembersDefendingPlayer)
{
    EXPECT_TRUE(runsStatic(kAttacks));
    const QStringList reasons = reasonsFor(kAttacks, kAttacksChain);
    EXPECT_EQ(reasons, QStringList{}) << reasons.join(",").toStdString();
}

TEST(T8_273TriggerParametersStaticP3, AttacksAskingChainStaysManual)
{
    // A chain that targets asks the player: a static run has nobody to ask.
    const QStringList reasons = reasonsFor(kAttacks, {QStringLiteral("TrigClearRem:DB$ Pump | ValidTgts$ Creature")});
    EXPECT_TRUE(reasons.contains(staticReason(QStringLiteral("Attacks")))) << reasons.join(",").toStdString();
}

TEST(T8_273TriggerParametersStaticP3, BecomeMonarchRemembersTriggeredPlayer)
{
    const QString line = QStringLiteral("Mode$ BecomeMonarch | ValidPlayer$ Opponent | Static$ True | Execute$ DBRem");
    EXPECT_TRUE(runsStatic(line));
    const QStringList reasons =
        reasonsFor(line, {QStringLiteral("DBRem:DB$ Bookkeeping | RememberObjects$ TriggeredPlayer")});
    EXPECT_EQ(reasons, QStringList{}) << reasons.join(",").toStdString();
}

TEST(T8_273TriggerParametersStaticP3, BecomeMonarchRememberedOpponentStaysManual)
{
    // Palace Jailer: `Player.OpponentOf Remembered` is a player word the shared filter cannot judge yet.
    EXPECT_TRUE(runsStatic(kBecomeMonarch));
    const QStringList reasons = effectReasonsFor(kBecomeMonarch, kPalaceJailerChain, true);
    EXPECT_TRUE(reasons.contains(QStringLiteral("trigger-param:BecomeMonarch.ValidPlayer")))
        << reasons.join(",").toStdString();
}

TEST(T8_273TriggerParametersStaticP3, WithoutStaticTrueNothingRuns)
{
    EXPECT_FALSE(runsStatic(QStringLiteral("Mode$ Attacks | ValidCard$ Card.Self | Execute$ TrigClearRem")));
    EXPECT_FALSE(runsStatic(QStringLiteral("Mode$ Always | IsPresent$ Creature.YouCtrl | Execute$ DBDraw")));
}
