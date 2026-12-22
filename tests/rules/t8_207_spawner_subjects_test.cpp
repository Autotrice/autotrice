// SPAWNER-REF: a `Spawner>`-prefixed subject names an object of the trigger that spawned this link (a reflexive
// trigger or a delayed trigger), not of this link's own event. The offer carries the spawning trigger's record, so
// the inner subject is read exactly like the bare form. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
/// Checks the whole face and reports every reason that keeps it manual.
void expectSupported(const char *script)
{
    const FaceSupport s = checkSupport(CardScript::parse(QString::fromLatin1(script)).faces[0]);
    QStringList bad;
    if (s.abilities.isEmpty()) {
        bad << QStringLiteral("no abilities");
    }
    for (const AbilitySupport &a : s.abilities) {
        if (!a.supported) {
            bad << (a.reasons.isEmpty() ? QStringList{a.source} : a.reasons);
        }
    }
    EXPECT_TRUE(bad.isEmpty()) << bad.join(QLatin1String(", ")).toStdString();
}
} // namespace

TEST(SpawnerSubjectsTest, DefinedSpawnerFormsReadTheInnerSubject)
{
    const DefinedSpec card = DefinedSpec::parse(QStringLiteral("Spawner>TriggeredCard"));
    EXPECT_EQ(card.kind, DefinedSpec::Triggered);
    EXPECT_TRUE(card.spawner);
    EXPECT_EQ(card.form, QStringLiteral("Spawner>TriggeredCard"));
    EXPECT_TRUE(card.reasons(QStringLiteral("ChangeZone"), false).isEmpty());

    const DefinedSpec attacker = DefinedSpec::parse(QStringLiteral("Spawner>TriggeredAttackerLKICopy"));
    EXPECT_EQ(attacker.kind, DefinedSpec::TriggeredAttacker);
    EXPECT_TRUE(attacker.spawner);
    EXPECT_TRUE(attacker.lkiCopy);
    EXPECT_TRUE(attacker.reasons(QStringLiteral("Destroy"), false).isEmpty());

    const DefinedSpec spell = DefinedSpec::parse(QStringLiteral("Spawner>TriggeredSpellAbility"));
    EXPECT_EQ(spell.kind, DefinedSpec::StackObject);
    EXPECT_EQ(spell.stackRef, DefinedSpec::StackRef::TriggeredSpellAbility);
    EXPECT_TRUE(spell.spawner);
}

TEST(SpawnerSubjectsTest, CombinedKeepsTheSpawnerOnItsPart)
{
    const DefinedSpec both = DefinedSpec::parse(QStringLiteral("Self & Spawner>TriggeredAttackerLKICopy"));
    ASSERT_EQ(both.kind, DefinedSpec::Combined);
    ASSERT_EQ(both.parts.size(), 2);
    EXPECT_EQ(both.parts[0].kind, DefinedSpec::Self);
    EXPECT_FALSE(both.parts[0].spawner);
    EXPECT_EQ(both.parts[1].kind, DefinedSpec::TriggeredAttacker);
    EXPECT_TRUE(both.parts[1].spawner);
    EXPECT_TRUE(both.reasons(QStringLiteral("ChangeZone"), false).isEmpty());
}

TEST(SpawnerSubjectsTest, UnknownSpawnerSubjectStaysManual)
{
    const DefinedSpec bogus = DefinedSpec::parse(QStringLiteral("Spawner>Bogus"));
    const QStringList reasons = bogus.reasons(QStringLiteral("ChangeZone"), false);
    ASSERT_EQ(reasons.size(), 1);
    EXPECT_EQ(reasons[0], QStringLiteral("defined:ChangeZone.Spawner>Bogus"));
}

// Desert Warfare: the delayed trigger returns the card that set the spawning trigger off.
TEST(SpawnerSubjectsTest, DelayedReturnOfTheSpawnerCardIsSupported)
{
    expectSupported("Name:Test Desert Return\nManaCost:1 G\nTypes:Enchantment\n"
                              "T:Mode$ ChangesZone | ValidCard$ Land.YouOwn | Origin$ Hand,Library | "
                              "Destination$ Graveyard | TriggerZones$ Battlefield | Execute$ TrigDelay\n"
                              "SVar:TrigDelay:DB$ DelayedTrigger | Mode$ Phase | Phase$ End of Turn | "
                              "ValidPlayer$ You | Execute$ TrigReturn\n"
                              "SVar:TrigReturn:DB$ ChangeZone | Defined$ Spawner>TriggeredCard | "
                              "GainControl$ True | Origin$ Graveyard | Destination$ Battlefield\n");
}

// Contempt: the delayed trigger returns the Aura itself and the attacker that set the spawning trigger off.
TEST(SpawnerSubjectsTest, DelayedBounceOfSpawnerAttackerAndSelfIsSupported)
{
    expectSupported("Name:Test Bounce Aura\nManaCost:1 U\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
                              "T:Mode$ Attacks | ValidCard$ Card.EnchantedBy | Execute$ DelBounce | "
                              "TriggerZones$ Battlefield\n"
                              "SVar:DelBounce:DB$ DelayedTrigger | Mode$ Phase | Phase$ EndCombat | "
                              "ValidPlayer$ Player | Execute$ BounceCritter\n"
                              "SVar:BounceCritter:DB$ ChangeZone | "
                              "Defined$ Self & Spawner>TriggeredAttackerLKICopy | Origin$ Battlefield | "
                              "Destination$ Hand\n");
}

// Infinite Authority: the delayed trigger destroys the creature that blocked the enchanted creature.
TEST(SpawnerSubjectsTest, DelayedDestroyOfTheSpawnerBlockerIsSupported)
{
    expectSupported("Name:Test Block Punish\nManaCost:W W\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
                              "T:Mode$ AttackerBlockedByCreature | ValidCard$ Creature.EnchantedBy | "
                              "ValidBlocker$ Creature.toughnessLE3 | Execute$ DelTrigBlocker | "
                              "TriggerZones$ Battlefield\n"
                              "SVar:DelTrigBlocker:DB$ DelayedTrigger | Mode$ Phase | Phase$ EndCombat | "
                              "ValidPlayer$ Player | Execute$ TrigDestroyBlocker\n"
                              "SVar:TrigDestroyBlocker:DB$ Destroy | Defined$ Spawner>TriggeredBlockerLKICopy | "
                              "RememberDestroyed$ True\n");
}

// Breeches, the Blastmaker: the reflexive trigger copies the spell that spawned it.
TEST(SpawnerSubjectsTest, ReflexCopyOfTheSpawnerSpellIsSupported)
{
    expectSupported("Name:Test Copy Reflex\nManaCost:1 U\nTypes:Creature Goblin\nPT:1/1\n"
                              "T:Mode$ SpellCast | ValidCard$ Card.YouCtrl | TriggerZones$ Battlefield | "
                              "Execute$ TrigFlip | ValidActivatingPlayer$ You\n"
                              "SVar:TrigFlip:AB$ FlipCoin | WinSubAbility$ DBImmediate\n"
                              "SVar:DBImmediate:DB$ ImmediateTrigger | Execute$ TrigCopy\n"
                              "SVar:TrigCopy:DB$ CopySpellAbility | Defined$ Spawner>TriggeredSpellAbility | "
                              "MayChooseTarget$ True\n");
}
