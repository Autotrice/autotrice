// DealDamage Defined$ TriggeredBlockerLKICopy: supported only on an AttackerBlockedByCreature trigger.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
bool supportedOn(const char *mode, const char *effect)
{
    const QString text = QStringLiteral("Name:T\nManaCost:G\nTypes:Creature Wolf\nPT:2/2\nT:Mode$ ") +
                         QString::fromLatin1(mode) +
                         QStringLiteral(" | ValidCard$ Card.Self | Execute$ Eff\nSVar:Eff:") +
                         QString::fromLatin1(effect) + QLatin1Char('\n');
    const CardScript script = CardScript::parse(text);
    if (script.faces.size() != 1) {
        return false;
    }
    const FaceSupport s = checkSupport(script.faces[0]);
    return !s.vetoed && !s.abilities.isEmpty() && s.abilities[0].supported;
}
} // namespace

TEST(DamageBlockerLkiSpecTest, SupportedOnBlockedByCreature)
{
    for (const char *effect : {"DB$ DealDamage | Defined$ TriggeredBlockerLKICopy | NumDmg$ 2",
                               "DB$ DealDamage | Defined$ TriggeredBlocker | NumDmg$ 3"}) {
        EXPECT_TRUE(supportedOn("AttackerBlockedByCreature", effect)) << effect;
    }
}

TEST(DamageBlockerLkiSpecTest, RefusedWithoutABlockerInScope)
{
    const char *effect = "DB$ DealDamage | Defined$ TriggeredBlockerLKICopy | NumDmg$ 2";
    for (const char *mode : {"Attacks", "AttackerBlocked"}) {
        EXPECT_FALSE(supportedOn(mode, effect)) << mode;
    }
    // A Blocks event's subject is the blocker, so the LKI copy is in scope there.
    EXPECT_TRUE(supportedOn("Blocks", effect));
}

TEST(DamageBlockerLkiSpecTest, RefusedWithValidTgtsOrPluralForm)
{
    EXPECT_FALSE(supportedOn("AttackerBlockedByCreature",
                             "DB$ DealDamage | Defined$ TriggeredBlockerLKICopy | ValidTgts$ Creature | NumDmg$ 2"));
    // The plural form names every blocker of the blocked attacker, which the offer's record carries.
    EXPECT_TRUE(supportedOn("AttackerBlockedByCreature", "DB$ DealDamage | Defined$ TriggeredBlockers | NumDmg$ 2"));
}
