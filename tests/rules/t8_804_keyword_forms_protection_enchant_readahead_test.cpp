// t8-804: Animate Dead (stays manual), a granted Read ahead (Barbara Wright) and a
// granted Protection from NotCommanderColorID (Commander's Plate). Scripts are made-up cards with the same shapes.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/protection_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
FaceSupport supportOf(const QString &text)
{
    return checkSupport(CardScript::parse(text).faces[0]);
}

/// Empty when every ability, trigger line and keyword is supported; otherwise what was refused.
QStringList refusals(const QString &text)
{
    const FaceSupport s = supportOf(text);
    QStringList out = s.vetoReasons;
    for (const auto &a : s.abilities) {
        if (!a.supported || !a.reasons.isEmpty()) {
            out.append(a.source + QLatin1Char('=') + a.reasons.join(QLatin1Char('/')));
        }
    }
    for (const auto &k : s.keywordLines) {
        for (const QString &r : k.reasons) {
            out.append(k.source + QLatin1Char('=') + r);
        }
    }
    return out;
}

bool fullySupported(const QString &text)
{
    const QStringList r = refusals(text);
    EXPECT_TRUE(r.isEmpty()) << "error: REASONS804 " << r.join(QLatin1Char(',')).toStdString();
    return r.isEmpty();
}
} // namespace

TEST(T8804, ReadAheadGrantedByAStaticIsSupported)
{
    EXPECT_TRUE(fullySupported(
        QStringLiteral("Name:Test Teacher\nManaCost:1 W\nTypes:Creature Human\nPT:1/3\n"
                       "S:Mode$ Continuous | Affected$ Saga.YouCtrl | AddKeyword$ Read ahead | Description$ x\n")));
}

TEST(T8804, ProtectionFromNotCommanderColorIDGrantIsSupported)
{
    EXPECT_TRUE(fullySupported(QStringLiteral(
        "Name:Test Plate\nManaCost:1\nTypes:Artifact Equipment\n"
        "S:Mode$ Continuous | AffectedDefined$ Equipped | Affected$ Creature | AddPower$ 3 | AddToughness$ 3 | "
        "AddKeyword$ Protection from NotCommanderColorID | Description$ x\nK:Equip:5\n")));
}

TEST(T8804, AnimateDeadShapeIsSupported)
{
    // t8-950b: the Animate that swaps `Enchant:Creature.inZoneGraveyard` for `Enchant:Creature.IsRemembered` is read
    // (the removal is kept as an enchant removal, judged by effectiveEnchantKeywords), so nothing is refused.
    EXPECT_TRUE(
        refusals(QStringLiteral(
                     "Name:Test Animate\nManaCost:1 B\nTypes:Enchantment Aura\n"
                     "K:Enchant:Creature.inZoneGraveyard:creature card in a graveyard\n"
                     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | IsPresent$ "
                     "Card.StrictlySelf | Execute$ TrigReanimate | TriggerDescription$ x\n"
                     "SVar:TrigReanimate:DB$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | Defined$ "
                     "Enchanted | "
                     "RememberChanged$ True | GainControl$ True | SubAbility$ DBAnimate\n"
                     "SVar:DBAnimate:DB$ Animate | Defined$ Self | Keywords$ Enchant:Creature.IsRemembered:creature "
                     "put onto the "
                     "battlefield with CARDNAME | RemoveKeywords$ Enchant:Creature.inZoneGraveyard:creature card in a "
                     "graveyard | "
                     "Duration$ Permanent | SubAbility$ DBAttach\n"
                     "SVar:DBAttach:DB$ Attach | Defined$ Remembered | SubAbility$ DBDelay\n"
                     "SVar:DBDelay:DB$ DelayedTrigger | Mode$ ChangesZone | ValidCard$ Card.Self | Origin$ Battlefield "
                     "| Execute$ "
                     "TrigSacrifice | RememberObjects$ RememberedLKI | TriggerDescription$ x\n"
                     "SVar:TrigSacrifice:DB$ SacrificeAll | Defined$ DelayTriggerRememberedLKI\n"
                     "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Any | ValidCard$ Card.Self | Execute$ "
                     "DBCleanup | "
                     "Static$ True\nSVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
                     "S:Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | AddPower$ -1 | "
                     "Description$ x\n"))
            .isEmpty());
}

TEST(T8804, NotCommanderColorIDProtectionReadsTheHolderCommanderIdentity)
{
    const ProtectionSpec spec = ProtectionSpec::parse(QStringLiteral("Protection from NotCommanderColorID"));
    ASSERT_TRUE(spec.present);
    CardFacts red;
    red.colorsKnown = true;
    red.colors = {QStringLiteral("Red")};
    ProtectionHolder holder;
    holder.commanderColorsKnown = true;
    holder.commanderColors = {QStringLiteral("White")};
    EXPECT_EQ(spec.matches(red, &holder), Match::Yes);
    holder.commanderColors = {QStringLiteral("Red")};
    EXPECT_EQ(spec.matches(red, &holder), Match::No);
    EXPECT_EQ(spec.matches(red, nullptr), Match::Unknown);
    holder.commanderColorsKnown = false; // another player's Plate may be the grantor: stay unsure
    EXPECT_EQ(spec.matches(red, &holder), Match::Unknown);
    holder.commanderColorsKnown = true;
    holder.commanderColors.clear();
    EXPECT_EQ(spec.matches(red, &holder), Match::Yes) << "colorless commander protects from every color";
    holder.noCommander = true; // CR 903.4f: no commander, no protection
    EXPECT_EQ(spec.matches(red, &holder), Match::No);
}
