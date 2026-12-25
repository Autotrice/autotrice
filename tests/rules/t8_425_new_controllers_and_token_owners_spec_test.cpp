// T8-425: new controllers and token owners. `NewController$ RememberedController` (the controller of the cards an
// earlier link remembered), `NewController$ Remembered` after a Clash's RememberClasher$, and the token owners
// `NonTargeted` (each player but the link's target) and `Player.controlsCreature_EQX` (the players with the fewest
// creatures). Scripts are made-up cards, kept to the shape of the blocked cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const char *text)
{
    const FaceSupport s = checkSupport(CardScript::parse(QString::fromLatin1(text)).faces[0]);
    QStringList out = s.vetoReasons;
    for (const AbilitySupport &a : s.abilities) {
        out.append(a.reasons);
    }
    return out;
}

std::string joined(const QStringList &reasons)
{
    return reasons.join(QStringLiteral("\n")).toStdString();
}

const char *kAuthorityHead = "Name:Test Authority\nManaCost:1 W\nTypes:Enchantment\n"
                             "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | "
                             "Execute$ TrigExile\n";
const char *kAuthorityTail = "SVar:DBGain:DB$ GainControl | Defined$ Self | NewController$ RememberedController | "
                             "ConditionCheckSVar$ X | SubAbility$ DBCleanup\n"
                             "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
                             "SVar:X:Remembered$Amount\n";
} // namespace

TEST(T8425NewControllersAndTokenOwnersSpecTest, RememberedControllerReadsTheExiledCardsController)
{
    // Act of Authority: exile a target artifact or enchantment, then hand this enchantment to its controller.
    const QByteArray text = QByteArray(kAuthorityHead) +
                            "SVar:TrigExile:DB$ ChangeZone | ValidTgts$ Artifact,Enchantment | Origin$ Battlefield | "
                            "Destination$ Exile | RememberChanged$ True | SubAbility$ DBGain\n" +
                            QByteArray(kAuthorityTail);
    const QStringList reasons = reasonsOf(text.constData());
    EXPECT_TRUE(reasons.isEmpty()) << joined(reasons);
}

TEST(T8425NewControllersAndTokenOwnersSpecTest, RememberedControllerNeedsAnEarlierRememberingLink)
{
    const QByteArray text = QByteArray(kAuthorityHead) +
                            "SVar:TrigExile:DB$ ChangeZone | ValidTgts$ Artifact,Enchantment | Origin$ Battlefield | "
                            "Destination$ Exile | SubAbility$ DBGain\n" +
                            QByteArray(kAuthorityTail);
    EXPECT_TRUE(reasonsOf(text.constData()).contains(QStringLiteral("newController:RememberedController")));
}

TEST(T8425NewControllersAndTokenOwnersSpecTest, ClashClasherIsRememberedForTheBranchThatNamesIt)
{
    // Captivating Glance: clash with an opponent; the loser's controller gains the enchanted creature.
    const char *glance =
        "Name:Test Glance\nManaCost:2 U\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
        "T:Mode$ Phase | Phase$ End of Turn | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ CaptiveClash\n"
        "SVar:CaptiveClash:DB$ Clash | WinSubAbility$ YouControl | OtherwiseSubAbility$ OppControl | "
        "RememberClasher$ True | SubAbility$ DBCleanup\n"
        "SVar:YouControl:DB$ GainControl | Defined$ Enchanted | NewController$ You\n"
        "SVar:OppControl:DB$ GainControl | Defined$ Enchanted | NewController$ Remembered\n"
        "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n";
    const QStringList reasons = reasonsOf(glance);
    EXPECT_TRUE(reasons.isEmpty()) << joined(reasons);
}

TEST(T8425NewControllersAndTokenOwnersSpecTest, RememberedNeedsTheClashThatRemembersTheClasher)
{
    const char *glance =
        "Name:Test Glance\nManaCost:2 U\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
        "T:Mode$ Phase | Phase$ End of Turn | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ CaptiveClash\n"
        "SVar:CaptiveClash:DB$ Clash | WinSubAbility$ YouControl | OtherwiseSubAbility$ OppControl | "
        "SubAbility$ DBCleanup\n"
        "SVar:YouControl:DB$ GainControl | Defined$ Enchanted | NewController$ You\n"
        "SVar:OppControl:DB$ GainControl | Defined$ Enchanted | NewController$ Remembered\n"
        "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n";
    EXPECT_TRUE(reasonsOf(glance).contains(QStringLiteral("newController:Remembered")));
}

TEST(T8425NewControllersAndTokenOwnersSpecTest, NonTargetedTokenOwnerNeedsTheLinksPlayerTarget)
{
    // Death by Dragons: each player other than the targeted player makes a Dragon.
    const QByteArray withTarget =
        "Name:Test Dragons\nManaCost:4 R R\nTypes:Sorcery\n"
        "A:SP$ Token | ValidTgts$ Player | TokenScript$ r_5_5_dragon_flying | TokenOwner$ NonTargeted\n";
    const QStringList reasons = reasonsOf(withTarget.constData());
    EXPECT_TRUE(reasons.isEmpty()) << joined(reasons);
    const QByteArray withoutTarget = "Name:Test Dragons\nManaCost:4 R R\nTypes:Sorcery\n"
                                     "A:SP$ Token | TokenScript$ r_5_5_dragon_flying | TokenOwner$ NonTargeted\n";
    EXPECT_TRUE(reasonsOf(withoutTarget.constData()).contains(QStringLiteral("token-owner:NonTargeted")));
}

TEST(T8425NewControllersAndTokenOwnersSpecTest, FewestCreaturesTokenOwnerNeedsItsXSVar)
{
    // Gor Muldrak: each player who controls the fewest creatures makes a Salamander Warrior.
    const QByteArray muldrak =
        "Name:Test Muldrak\nManaCost:1 G U\nTypes:Legendary Creature Human Scout\nPT:3/2\n"
        "T:Mode$ Phase | Phase$ End of Turn | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigToken\n"
        "SVar:TrigToken:DB$ Token | TokenScript$ u_4_3_salamander_warrior | "
        "TokenOwner$ Player.controlsCreature_EQX\n"
        "SVar:X:PlayerCountPlayers$LowestValid Creature.YouCtrl\n";
    const QStringList reasons = reasonsOf(muldrak.constData());
    EXPECT_TRUE(reasons.isEmpty()) << joined(reasons);
    const QByteArray otherX =
        "Name:Test Muldrak\nManaCost:1 G U\nTypes:Legendary Creature Human Scout\nPT:3/2\n"
        "T:Mode$ Phase | Phase$ End of Turn | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigToken\n"
        "SVar:TrigToken:DB$ Token | TokenScript$ u_4_3_salamander_warrior | "
        "TokenOwner$ Player.controlsCreature_EQX\n"
        "SVar:X:PlayerCountPlayers$HighestValid Creature.YouCtrl\n";
    const QStringList otherReasons = reasonsOf(otherX.constData());
    EXPECT_TRUE(otherReasons.contains(QStringLiteral("token-owner:Player.controlsCreature_EQX")))
        << joined(otherReasons);
}

TEST(T8425NewControllersAndTokenOwnersSpecTest, TokenWithPlayerTargetNamesTheTargetAsOwner)
{
    // Questing Phelddagrif: "Target opponent creates a 1/1 Hippo" (TokenOwner$ Opponent); Rootcast Apprenticeship:
    // "Target player creates a Squirrel" (no TokenOwner).
    const QStringList opp = reasonsOf("Name:Test Hippo\nManaCost:1 G\nTypes:Creature Test\nPT:1/1\n"
                                      "A:AB$ Pump | Cost$ G | Defined$ Self | NumAtt$ +1 | NumDef$ +1 | SubAbility$ DBToken\n"
                                      "SVar:DBToken:DB$ Token | ValidTgts$ Opponent | TokenScript$ g_1_1_hippo | "
                                      "TokenOwner$ Opponent\n");
    EXPECT_TRUE(opp.isEmpty()) << joined(opp);
    const QStringList any = reasonsOf("Name:Test Squirrel\nManaCost:3 G\nTypes:Sorcery\n"
                                      "A:SP$ Token | ValidTgts$ Player | TokenScript$ g_1_1_squirrel\n");
    EXPECT_TRUE(any.isEmpty()) << joined(any);
}

TEST(T8425NewControllersAndTokenOwnersSpecTest, TokenWithCardTargetStillRefusesValidTgts)
{
    const QStringList r = reasonsOf("Name:Test Cardtgt\nManaCost:3 G\nTypes:Sorcery\n"
                                    "A:SP$ Token | ValidTgts$ Creature | TokenScript$ g_1_1_squirrel\n");
    EXPECT_TRUE(r.contains(QStringLiteral("token-param:Token.ValidTgts"))) << joined(r);
}
