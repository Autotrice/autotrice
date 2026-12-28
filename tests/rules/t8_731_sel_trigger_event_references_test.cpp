// t8-731: selector words that name an object of the firing trigger or the parent target. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{
bool supportedText(const char *text)
{
    const FaceSupport s = checkSupport(CardScript::parse(QString::fromLatin1(text)).faces[0]);
    if (s.abilities.isEmpty()) {
        return false;
    }
    for (const AbilitySupport &a : s.abilities) {
        if (!a.supported) {
            return false;
        }
    }
    return true;
}
} // namespace

// "Whenever equipped creature attacks, you may sacrifice a permanent other than that creature": the cost selector.
TEST(T8731SelTriggerEventReferences, NotDefinedTriggeredAttackerSelector)
{
    const ValidSelector sel = ValidSelector::parse("Permanent.Other+NotDefinedTriggeredAttacker");
    EXPECT_TRUE(sel.isSupported());
    CardFacts card;
    EXPECT_EQ(sel.matches(card), Match::Unknown);
    card.triggeredAttackerObject.known = true;
    EXPECT_EQ(sel.matches(card), Match::Yes);
    card.triggeredAttackerObject.isObject = true;
    EXPECT_EQ(sel.matches(card), Match::No);
}

TEST(T8731SelTriggerEventReferences, SawSacrificeCostSupported)
{
    EXPECT_TRUE(supportedText("Name:Test Saw\nManaCost:2\nTypes:Artifact Equipment\n"
                              "T:Mode$ Attacks | ValidCard$ Card.EquippedBy | Execute$ TrigDraw | "
                              "TriggerDescription$ x\n"
                              "SVar:TrigDraw:AB$ Draw | Cost$ Sac<1/Permanent.Other+NotDefinedTriggeredAttacker/"
                              "permanent other than the triggered attacker or CARDNAME>\n"
                              "K:Equip:2\n"));
}

// The other words of the slice need facts the server does not keep yet (a battle's protector, the sacrificed card's
// colours, the first target while the second is chosen): the scripts stay manual rather than run wrongly.
TEST(T8731SelTriggerEventReferences, UnmodelledEventWordsStayManual)
{
    EXPECT_FALSE(
        supportedText("Name:Test Raptor\nManaCost:2 R R\nTypes:Creature Dinosaur\nPT:4/4\n"
                      "T:Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Opponent | CombatDamage$ True | "
                      "TriggerZones$ Battlefield | Execute$ TrigDamage | TriggerDescription$ x\n"
                      "SVar:TrigDamage:DB$ DealDamage | ValidTgts$ Planeswalker.ControlledBy TriggeredTarget,"
                      "Battle.ProtectedBy TriggeredTarget | NumDmg$ X\n"
                      "SVar:X:TriggerCount$DamageAmount\n"));
    EXPECT_FALSE(supportedText("Name:Test Extraction\nManaCost:2 B\nTypes:Sorcery\n"
                               "A:SP$ Discard | Cost$ 2 B Sac<1/Creature> | ValidTgts$ Player | "
                               "DiscardValid$ Card.SharesColorWith Sacrificed | Mode$ RevealDiscardAll\n"));
    EXPECT_FALSE(supportedText("Name:Test Move\nManaCost:2 R\nTypes:Instant\n"
                               "A:SP$ TargetOnly | ValidTgts$ Creature.YouCtrl | RememberObjects$ ThisTargetedCard | "
                               "SubAbility$ DBDamage\n"
                               "SVar:DBDamage:DB$ DealDamage | ValidTgts$ Any.NotDefinedParentTarget,Player | "
                               "DamageSource$ ParentTarget | NumDmg$ 1\n"));
}
