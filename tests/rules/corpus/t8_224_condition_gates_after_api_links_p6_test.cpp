// T8-224: Condition gates after an earlier link of the same chain (parts 6 and 7 of the mechanism slice).
// The made-up scripts pin the shared reader changes; the real-card tests (FORGE_CARDSFOLDER) pin the cards the
// coverage dump listed for this part.

#include <QStringList>
#include <QtGlobal>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{

QStringList abilityReasons(const QString &script)
{
    const CardScript parsed = CardScript::parse(script);
    if (parsed.faces.isEmpty()) {
        return {QStringLiteral("unparsed-face")};
    }
    QStringList all;
    for (const AbilitySupport &a : checkSupport(parsed.faces[0]).abilities) {
        all.append(a.reasons);
    }
    return all;
}

bool supported(const QString &script)
{
    const CardScript parsed = CardScript::parse(script);
    if (parsed.faces.isEmpty()) {
        return false;
    }
    const FaceSupport support = checkSupport(parsed.faces[0]);
    return support.abilities.size() == 1 && support.abilities[0].supported;
}

/// The Forge cardsfolder, indexed once for every real-card test (they skip when FORGE_CARDSFOLDER is unset).
const CardScriptLibrary &cards()
{
    static CardScriptLibrary library;
    static bool indexed = false;
    if (!indexed) {
        indexed = library.index(qEnvironmentVariable("FORGE_CARDSFOLDER")) > 0;
    }
    return library;
}

/// Every support reason of every face of the real card @p name.
QStringList reasonsOf(const QString &name)
{
    const auto found = cards().find(name);
    if (!found) {
        return {QStringLiteral("card-not-found")};
    }
    QStringList all;
    for (const CardFace &face : found.script->faces) {
        for (const AbilitySupport &a : checkSupport(face).abilities) {
            all.append(a.reasons);
        }
    }
    return all;
}

const QString afterExplore = QStringLiteral("condition:after-explore");
const QString afterToken = QStringLiteral("condition:after-token");
const QString afterPutCounter = QStringLiteral("condition:after-putcounter");

} // namespace

// Amalia Benavides Aguirre: Explore, then DestroyAll gated on the source's power. The guard re-reads the gate when
// the DestroyAll step runs, so the explore is no longer a reason to stay manual.
TEST(T8224ConditionGatesAfterApiLinksP6, ExploreThenGatedDestroyAllIsReadAtStepTime)
{
    EXPECT_TRUE(supported(QStringLiteral("Name:Test Explorer\nManaCost:1 G\nTypes:Creature Scout\nPT:2/2\n"
                                         "A:SP$ Explore | SubAbility$ DBDestroy\n"
                                         "SVar:DBDestroy:DB$ DestroyAll | ValidCards$ Creature.Other | "
                                         "ConditionDefined$ Self | ConditionPresent$ Creature.powerEQ20\n")))
        << abilityReasons(QStringLiteral("Name:Test Explorer\nManaCost:1 G\nTypes:Creature Scout\nPT:2/2\n"
                                         "A:SP$ Explore | SubAbility$ DBDestroy\n"
                                         "SVar:DBDestroy:DB$ DestroyAll | ValidCards$ Creature.Other | "
                                         "ConditionDefined$ Self | ConditionPresent$ Creature.powerEQ20\n"))
               .join(' ')
               .toStdString();
}

TEST(T8224ConditionGatesAfterApiLinksP6, RealAmaliaBenavidesAguirreLeavesTheExploreGate)
{
    if (qEnvironmentVariable("FORGE_CARDSFOLDER").isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    const QStringList reasons = reasonsOf(QStringLiteral("Amalia Benavides Aguirre"));
    EXPECT_FALSE(reasons.contains(afterExplore)) << reasons.join(' ').toStdString();
}

// Edgar Markov's Coffin: a token is made, then a bloodline counter is put on, then the RemoveCounter gate reads
// those counters. A token changes only who is on the battlefield (and who controls it), so the gate stands.
TEST(T8224ConditionGatesAfterApiLinksP6, TokenThenGatedCounterReadIsSupported)
{
    const QString script = QStringLiteral(
        "Name:Test Coffin\nManaCost:2\nTypes:Artifact\n"
        "A:SP$ Token | TokenScript$ w_1_1_soldier | SubAbility$ DBPut\n"
        "SVar:DBPut:DB$ PutCounter | Defined$ Self | CounterType$ BLOODLINE | CounterNum$ 1 | SubAbility$ DBRemove\n"
        "SVar:DBRemove:DB$ RemoveCounter | ConditionPresent$ Card.Self+counters_GE3_BLOODLINE | "
        "CounterType$ BLOODLINE | CounterNum$ All\n");
    EXPECT_TRUE(supported(script)) << abilityReasons(script).join(' ').toStdString();
}

// Edgar Markov's Coffin: the gated RemoveCounter remembers the removed counters and the SetState after it is gated on
// that remembered size only. A skipped removal leaves the set empty, so the gate reads 0 and is supported.
TEST(T8224ConditionGatesAfterApiLinksP6, RememberedSizeGateAfterAGuardedRemovalIsSupported)
{
    const QString script =
        QStringLiteral("Name:Test Coffin\nManaCost:no cost\nTypes:Artifact\n"
                       "A:SP$ PutCounter | CounterType$ BLOODLINE | CounterNum$ 1 | SubAbility$ DBRemove\n"
                       "SVar:DBRemove:DB$ RemoveCounter | ConditionPresent$ Card.Self+counters_GE3_BLOODLINE | "
                       "CounterType$ BLOODLINE | CounterNum$ All | RememberRemoved$ True | SubAbility$ DBTransform\n"
                       "SVar:DBTransform:DB$ SetState | Defined$ Self | Mode$ Transform | ConditionCheckSVar$ X | "
                       "ConditionSVarCompare$ GE3 | SubAbility$ DBCleanup\n"
                       "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\nSVar:X:Count$RememberedSize\n");
    EXPECT_TRUE(supported(script)) << abilityReasons(script).join(' ').toStdString();
}

TEST(T8224ConditionGatesAfterApiLinksP6, RealEdgarMarkovsCoffinLeavesTheTokenGate)
{
    if (qEnvironmentVariable("FORGE_CARDSFOLDER").isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    // The gated RemoveCounter remembers how many it removed, and the later SetState is gated on that remembered size:
    // the guard measures 0 when the removal was skipped, so the chain is supported (#3622).
    const QStringList reasons = reasonsOf(QStringLiteral("Edgar Markov's Coffin"));
    EXPECT_FALSE(reasons.contains(afterToken)) << reasons.join(' ').toStdString();
    EXPECT_FALSE(reasons.contains(afterPutCounter)) << reasons.join(' ').toStdString();
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(' ').toStdString();
}

// The control: a gate on the tokens an earlier Token link remembered still waits for them (their groups are only
// planned as the token step runs).
TEST(T8224ConditionGatesAfterApiLinksP6, AGateOnTheTokensCountStaysManual)
{
    const QString script = QStringLiteral("Name:Test Spawner\nManaCost:1 R\nTypes:Sorcery\n"
                                          "A:SP$ Token | TokenScript$ w_1_1_soldier | RememberTokens$ True | "
                                          "SubAbility$ DBDraw\n"
                                          "SVar:DBDraw:DB$ Draw | ConditionDefined$ Remembered | "
                                          "ConditionPresent$ Permanent+YouCtrl\n");
    EXPECT_TRUE(abilityReasons(script).contains(afterToken)) << abilityReasons(script).join(' ').toStdString();
}
