/** @file t8_1050_condition_after_token_test.cpp
 *  @brief t8-1050: a Token link does not disturb a Self-only counter gate that follows it (Edgar Markov's Coffin);
 *  a gate that also reads a second count a token can change stays refused. Made-up scripts only.
 *  @ingroup Tests
 */

#include "server_test_helpers.h"

#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/link_facts.h>
#include <libcockatrice/rules/script_support.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

using namespace rules;

namespace
{

class ScriptedServer : public FakeServer
{
public:
    rules::CardScriptLibrary library;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"coffin",
     "Name:Test Coffin\nManaCost:no cost\nTypes:Artifact\n"
     "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigToken\n"
     "SVar:TrigToken:DB$ Token | TokenScript$ w_1_1_spirit | SubAbility$ DBPut\n"
     "SVar:DBPut:DB$ PutCounter | CounterType$ BLOODLINE | CounterNum$ 1 | SubAbility$ DBRem\n"
     "SVar:DBRem:DB$ RemoveCounter | ConditionPresent$ Card.Self+counters_GE3_BLOODLINE | CounterType$ BLOODLINE | "
     "CounterNum$ All | RememberRemoved$ True | SubAbility$ DBSet\n"
     "SVar:DBSet:DB$ SetState | Defined$ Self | Mode$ Transform | ConditionCheckSVar$ X | ConditionSVarCompare$ GE3 | "
     "SubAbility$ DBClean\n"
     "SVar:DBClean:DB$ Cleanup | ClearRemembered$ True\nSVar:X:Count$RememberedSize\n"},
    {"drawgate", "Name:Test Drawgate\nManaCost:no cost\nTypes:Artifact\n"
                 "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigToken\n"
                 "SVar:TrigToken:DB$ Token | TokenScript$ w_1_1_spirit | SubAbility$ DBDraw\n"
                 "SVar:DBDraw:DB$ Draw | NumCards$ 1 | SubAbility$ DBRem\n"
                 "SVar:DBRem:DB$ Sacrifice | ConditionPresent$ Card.Self+counters_GE3_BLOODLINE | SacValid$ Self | "
                 "Optional$ True\n"},
    {"uprising",
     "Name:Test Uprising\nManaCost:2 R R\nTypes:Enchantment\n"
     "T:Mode$ Phase | Phase$ End of Turn | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigToken\n"
     "SVar:TrigToken:DB$ Token | TokenScript$ r_1_1_human | SubAbility$ DBSac\n"
     "SVar:DBSac:DB$ Sacrifice | ConditionPresent$ Permanent.YouCtrl | ConditionCompare$ EQ13 | SacValid$ Self | "
     "Optional$ True | RememberSacrificed$ True | SubAbility$ DBClean\n"
     "SVar:DBClean:DB$ Cleanup | ClearRemembered$ True\n"},
    {"spawner",
     "Name:Test Spawner2\nManaCost:1\nTypes:Sorcery\n"
     "A:SP$ Token | TokenScript$ w_1_1_soldier | RememberTokens$ True | SubAbility$ DBDraw\n"
     "SVar:DBDraw:DB$ Draw | NumCards$ 1 | ConditionDefined$ Remembered | ConditionPresent$ Permanent+YouCtrl\n"},
    {"drawputgate",
     "Name:Test Drawputgate\nManaCost:no cost\nTypes:Artifact\n"
     "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigToken\n"
     "SVar:TrigToken:DB$ Token | TokenScript$ w_1_1_spirit | SubAbility$ DBDraw\n"
     "SVar:DBDraw:DB$ Draw | NumCards$ 1 | SubAbility$ DBPut\n"
     "SVar:DBPut:DB$ PutCounter | CounterType$ BLOODLINE | CounterNum$ 1 | SubAbility$ DBRem\n"
     "SVar:DBRem:DB$ Sacrifice | ConditionPresent$ Card.Self+counters_GE3_BLOODLINE | SacValid$ Self | "
     "Optional$ True\n"},
    {"selfgate2", "Name:Test Selfgate Two\nManaCost:no cost\nTypes:Artifact\n"
                  "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigToken\n"
                  "SVar:TrigToken:DB$ Token | TokenScript$ w_1_1_spirit | SubAbility$ DBRem\n"
                  "SVar:DBRem:DB$ Sacrifice | ConditionPresent$ Card.Self+counters_GE3_BLOODLINE | ConditionPresent2$ "
                  "Permanent.YouCtrl | ConditionCompare2$ EQ13 | SacValid$ Self | Optional$ True\n"},
};

class T81050ConditionAfterTokenTest : public ::testing::Test
{
protected:
    ScriptedServer server;

    void SetUp() override
    {
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
    }
};

QStringList reasonsOf(ScriptedServer &server, const QString &name)
{
    const auto found = server.library.find(name);
    QStringList reasons;
    if (!found.script) {
        ADD_FAILURE() << name.toStdString();
        return reasons;
    }
    for (const rules::CardFace &face : found.script->faces) {
        for (const auto &ability : rules::checkSupport(face).abilities) {
            reasons += ability.reasons;
        }
    }
    return reasons;
}

TEST_F(T81050ConditionAfterTokenTest, ASelfCounterTestIsNotBlamedOnAToken)
{
    // The Token before the counter test does not disturb it; the guarded PutCounter/RemoveCounter/SetState chain is
    // supported (#3622), so neither it nor the Token leaves a condition:after- refusal.
    const QStringList reasons = reasonsOf(server, "Test Coffin");
    EXPECT_FALSE(reasons.contains(QStringLiteral("condition:after-token"))) << reasons.join(' ').toStdString();
    EXPECT_FALSE(reasons.contains(QStringLiteral("condition:after-putcounter"))) << reasons.join(' ').toStdString();
}

TEST_F(T81050ConditionAfterTokenTest, ASecondCountATokenCanChangeStaysRefused)
{
    const QStringList reasons = reasonsOf(server, "Test Selfgate Two");
    EXPECT_TRUE(reasons.contains(QStringLiteral("condition:after-token"))) << reasons.join(' ').toStdString();
}

TEST_F(T81050ConditionAfterTokenTest, ATokenRefusalIsNotBlamedOnAnUnrelatedLaterLink)
{
    // Token -> Draw -> Self gate: the Token (which still joins a Members read) is the conflict, Draw is not.
    const QStringList reasons = reasonsOf(server, "Test Drawgate");
    EXPECT_TRUE(reasons.contains(QStringLiteral("condition:after-token"))) << reasons.join(' ').toStdString();
    EXPECT_FALSE(reasons.contains(QStringLiteral("condition:after-draw"))) << reasons.join(' ').toStdString();
}

TEST_F(T81050ConditionAfterTokenTest, ABoardCountAfterATokenStaysRefused)
{
    // The count of permanents is read before the token exists: a real conflict, still refused.
    const QStringList reasons = reasonsOf(server, "Test Uprising");
    EXPECT_TRUE(reasons.contains(QStringLiteral("condition:after-token"))) << reasons.join(' ').toStdString();
}

TEST_F(T81050ConditionAfterTokenTest, ATokenStillConflictsWithAThatCreatureGate)
{
    // No real Forge card has a Token link followed by a "that creature" gate, so that shape is not newly allowed:
    // the token's Members write disturbs a gate that reads the chain's own target, as every earlier write does.
    linkfacts::Writes writes;
    writes.add(ScriptAbility::parse(QStringLiteral("DB$ Token | TokenScript$ w_1_1_soldier")));
    linkfacts::Reads reads;
    reads.facts.bits = linkfacts::Members;
    reads.onTargeted = true;
    EXPECT_TRUE(linkfacts::conflicts(reads, writes));
    reads.onTargeted = false;
    EXPECT_TRUE(linkfacts::conflicts(reads, writes));
}

TEST_F(T81050ConditionAfterTokenTest, TheLabelNamesTheFirstLinkThatConflictsNotAnUnrelatedDraw)
{
    // Token -> Draw -> PutCounter -> Self counter gate: Draw writes only Hand and Library, so PutCounter is named.
    const QStringList reasons = reasonsOf(server, "Test Drawputgate");
    EXPECT_FALSE(reasons.contains(QStringLiteral("condition:after-draw"))) << reasons.join(' ').toStdString();
    EXPECT_TRUE(reasons.contains(QStringLiteral("condition:after-putcounter"))) << reasons.join(' ').toStdString();
}

TEST_F(T81050ConditionAfterTokenTest, ARememberedTokenGateStaysRefusedAfterToken)
{
    const QStringList reasons = reasonsOf(server, "Test Spawner2");
    EXPECT_TRUE(reasons.contains(QStringLiteral("condition:after-token"))) << reasons.join(' ').toStdString();
}

} // namespace
