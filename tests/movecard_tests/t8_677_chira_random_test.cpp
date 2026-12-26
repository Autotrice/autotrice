// Chira, All In: the coin and dice batches parse; the three Random$ triggers stay refused
// (no random-discard, random-target or random-dilemma event is tracked, so a Random$ trigger could not be judged).

#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/trigger_spec.h>

using namespace rules;

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{
TriggerSpec specOf(const char *params)
{
    return TriggerSpec::parse(ScriptAbility::parse(QString::fromLatin1(params)));
}
} // namespace

TEST(ChiraRandomTriggers, DiscardedAllRandom)
{
    const TriggerSpec s = specOf("Mode$ DiscardedAll | TriggerZones$ Battlefield | ValidPlayer$ You | Random$ True | "
                                 "Execute$ X");
    EXPECT_FALSE(s.supported());
    EXPECT_TRUE(s.unsupported.join(",").contains(QStringLiteral("Random"))) << s.unsupported.join(",").toStdString();
}

TEST(ChiraRandomTriggers, BecomesTargetOnceRandom)
{
    const TriggerSpec s = specOf("Mode$ BecomesTargetOnce | TriggerZones$ Battlefield | ValidCause$ Card.YouCtrl | "
                                 "Random$ True | Execute$ X | Secondary$ True");
    EXPECT_FALSE(s.supported());
    EXPECT_TRUE(s.unsupported.join(",").contains(QStringLiteral("Random"))) << s.unsupported.join(",").toStdString();
}

TEST(ChiraRandomTriggers, FacesDilemmaRandom)
{
    const TriggerSpec s = specOf("Mode$ FacesDilemma | TriggerZones$ Battlefield | ValidPlayer$ You | Random$ True | "
                                 "Execute$ X | Secondary$ True");
    EXPECT_FALSE(s.supported());
    EXPECT_TRUE(s.unsupported.join(",").contains(QStringLiteral("Random"))) << s.unsupported.join(",").toStdString();
}

TEST(ChiraRandomTriggers, CoinAndDiceOnce)
{
    const TriggerSpec c = specOf("Mode$ FlippedCoinOnce | TriggerZones$ Battlefield | ValidPlayer$ You | Execute$ X | "
                                 "Secondary$ True");
    EXPECT_TRUE(c.supported()) << c.unsupported.join(",").toStdString();
    const TriggerSpec d = specOf("Mode$ RolledDieOnce | TriggerZones$ Battlefield | ValidPlayer$ You | Execute$ X | "
                                 "Secondary$ True");
    EXPECT_TRUE(d.supported()) << d.unsupported.join(",").toStdString();
}
