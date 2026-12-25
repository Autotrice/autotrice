// t8-655: static grants and cost statics. Dash cost reductions are read; the grants and statics below stay manual
// until the server can run them, and each test pins the exact reason so a half-accepted script cannot slip through.
// Scripts are copies of the card shapes; the checks go through checkSupport only.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/cost.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
FaceSupport check(const char *text)
{
    return checkSupport(CardScript::parse(QString::fromLatin1(text)).faces[0]);
}
} // namespace

TEST(StaticGrantsAndCostStatics, DashCostReductionIsRead)
{
    const FaceSupport s = check("Name:T\nManaCost:3 R\nTypes:Creature Orc\nPT:3/3\n"
                                "S:Mode$ ReduceCost | ValidCard$ Card | ValidSpell$ Spell.Dash | Activator$ You | "
                                "Amount$ 2\nK:Dash:2 R\n");
    EXPECT_FALSE(s.vetoed) << s.vetoReasons.join(";").toStdString();
}

TEST(StaticGrantsAndCostStatics, UnlockCostReductionStaysManualUntilUnlockingIsPriced)
{
    // Doors are unlocked by a direct command; no payment seam reads a cost static for it yet.
    const FaceSupport s = check("Name:T\nManaCost:W U\nTypes:Enchantment Creature Fox\nPT:2/3\n"
                                "S:Mode$ ReduceCost | ValidSpell$ Static.Unlock | Activator$ You | Amount$ 1\n");
    EXPECT_TRUE(s.vetoed);
    EXPECT_TRUE(s.vetoReasons.contains(QStringLiteral("static:ReduceCost:validSpell:Static.Unlock")));
}

TEST(StaticGrantsAndCostStatics, GrantedAbilityWithACounterOrUntapCostStaysManual)
{
    // The activation path pays a granted ability's mana, tap, sacrifice and loyalty parts; removing counters from or
    // untapping the source is not among them, so the grant would be offered and then charged wrongly.
    EXPECT_FALSE(Cost::parse(QStringLiteral("SubCounter<2/SPORE>")).isSupported());
    EXPECT_FALSE(Cost::parse(QStringLiteral("3 Q")).isSupported());
    const FaceSupport token =
        check("Name:T\nManaCost:3 G G\nTypes:Creature Fungus\nPT:4/4\n"
              "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddAbility$ MakeSaproling\n"
              "SVar:MakeSaproling:AB$ Token | Cost$ SubCounter<2/SPORE> | TokenScript$ g_1_1_saproling | TokenOwner$ "
              "You\n");
    EXPECT_TRUE(token.vetoReasons.contains(QStringLiteral("static-param:Continuous.AddAbility.Token")));
    const FaceSupport pump = check("Name:T\nManaCost:3\nTypes:Artifact Equipment\nK:Equip:0\n"
                                   "S:Mode$ Continuous | AffectedDefined$ Equipped | AddAbility$ UmbralPump\n"
                                   "SVar:UmbralPump:AB$ Pump | Cost$ 3 Q | NumAtt$ +2 | NumDef$ +2\n");
    EXPECT_TRUE(pump.vetoReasons.contains(QStringLiteral("static-param:Continuous.AddAbility.Pump")));
}

TEST(StaticGrantsAndCostStatics, GrantedAbilityWithAPayableCostIsRead)
{
    const FaceSupport pump = check("Name:T\nManaCost:3\nTypes:Artifact Equipment\nK:Equip:0\n"
                                   "S:Mode$ Continuous | AffectedDefined$ Equipped | AddAbility$ UmbralPump\n"
                                   "SVar:UmbralPump:AB$ Pump | Cost$ 3 T | NumAtt$ +2 | NumDef$ +2\n");
    EXPECT_FALSE(pump.vetoed) << pump.vetoReasons.join(";").toStdString();
}

TEST(StaticGrantsAndCostStatics, RemoveNonManaAbilitiesStaysManual)
{
    // The server tracks which abilities a land still has as facts only; activation is not gated on them yet.
    const FaceSupport s = check("Name:T\nManaCost:2 R\nTypes:Enchantment\n"
                                "S:Mode$ Continuous | Affected$ Land | RemoveNonManaAbilities$ True\n");
    EXPECT_TRUE(s.vetoReasons.contains(QStringLiteral("static-param:Continuous.RemoveNonManaAbilities")));
}
