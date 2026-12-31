/** @file train_t8_737_cumul_upkeep_test.cpp
 *  @brief A static that grants `Cumulative upkeep:<cost>` (Breath of Dreams, Decomposition, Mana Chains) is read as a
 *         granted upkeep trigger: age counter, then sacrifice unless the cost per counter is paid. Scripts are the
 *         Forge lines of the cards named.
 *  @ingroup Tests
 */

#include "game/server_card.h"
#include "server_test_helpers.h"

#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

const char *kBreath = "Name:Breath of Dreams\nManaCost:2 U U\nTypes:Enchantment\nK:Cumulative upkeep:U\n"
                      "S:Mode$ Continuous | Affected$ Creature.Green | AddKeyword$ Cumulative upkeep:1 | "
                      "Description$ Green creatures have \"Cumulative upkeep {1}.\"\n";
const char *kDecomposition =
    "Name:Decomposition\nManaCost:1 G\nTypes:Enchantment Aura\nK:Enchant:Creature.Black:black creature\n"
    "S:Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | AddKeyword$ Cumulative upkeep:PayLife<1>:"
    "Pay 1 life. | Description$ Enchanted creature has \"Cumulative upkeep-Pay 1 life.\"\n"
    "T:Mode$ ChangesZone | ValidCard$ Card.AttachedBy | Origin$ Battlefield | Destination$ Graveyard | "
    "Execute$ TrigLose | TriggerDescription$ When enchanted creature dies, its controller loses 2 life.\n"
    "SVar:TrigLose:DB$ LoseLife | Defined$ TriggeredCardController | LifeAmount$ 2\n";
const char *kManaChains =
    "Name:Mana Chains\nManaCost:2 U\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
    "S:Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | AddKeyword$ Cumulative upkeep:1 | "
    "Description$ Enchanted creature has \"Cumulative upkeep {1}.\"\n";

QStringList reasonsOf(const QString &text)
{
    const rules::CardScript script = rules::CardScript::parse(text);
    QStringList all;
    for (const auto &face : script.faces) {
        const rules::FaceSupport s = rules::checkSupport(face);
        for (const rules::AbilitySupport &a : s.abilities) {
            all.append(a.reasons);
        }
        for (const rules::KeywordSupport &k : s.keywordLines) {
            all.append(k.reasons);
        }
        all.append(s.vetoReasons);
    }
    return all;
}

} // namespace

TEST(T8737CumulUpkeep, GrantedCostsAreReadOnAllThreeCards)
{
    EXPECT_TRUE(reasonsOf(QString::fromLatin1(kBreath)).isEmpty());
    EXPECT_TRUE(reasonsOf(QString::fromLatin1(kDecomposition)).isEmpty());
    EXPECT_TRUE(reasonsOf(QString::fromLatin1(kManaChains)).isEmpty());
}

TEST(T8737CumulUpkeep, GrantBecomesATriggerGrantNotAKeyword)
{
    const rules::CardScript script = rules::CardScript::parse(QString::fromLatin1(kManaChains));
    const rules::CardFace &face = script.faces[0];
    ASSERT_EQ(face.statics.size(), 1);
    EXPECT_FALSE(face.statics[0].has(QStringLiteral("AddKeyword")));
    const QString trig = face.statics[0].param(QStringLiteral("AddTrigger"));
    ASSERT_FALSE(trig.isEmpty());
    const rules::ScriptAbility line = rules::ScriptAbility::parse(face.svars.value(trig));
    EXPECT_EQ(line.api, QStringLiteral("Phase"));
    EXPECT_EQ(line.param(QStringLiteral("ValidPlayer")), QStringLiteral("You"));
}

TEST(T8737CumulUpkeep, OtherGrantedKeywordsAreKept)
{
    const rules::CardScript script =
        rules::CardScript::parse(QStringLiteral("Name:T\nTypes:Enchantment\nS:Mode$ Continuous | Affected$ Creature | "
                                                "AddKeyword$ Flying & Cumulative upkeep:1\n"));
    const rules::ScriptAbility &s = script.faces[0].statics[0];
    EXPECT_EQ(s.param(QStringLiteral("AddKeyword")), QStringLiteral("Flying"));
    EXPECT_TRUE(s.has(QStringLiteral("AddTrigger")));
}

TEST(T8737CumulUpkeep, AnUnreadCostStaysRefused)
{
    // A cost the upkeep reader cannot run is left as the keyword grant, so it still shows its reason.
    const QStringList r = reasonsOf(QStringLiteral(
        "Name:T\nTypes:Enchantment\nS:Mode$ Continuous | Affected$ Creature | AddKeyword$ Cumulative upkeep:X\n"));
    EXPECT_FALSE(r.isEmpty());
}
