// T8-442: single effect options. Scripts are verbatim from the cardsfolder.

#include <QMap>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const char *text)
{
    FaceSupport support = checkSupport(CardScript::parse(QString::fromUtf8(text)).faces[0]);
    QStringList all;
    for (const AbilitySupport &a : support.abilities) {
        all.append(a.reasons);
    }
    return all;
}
} // namespace

TEST(T8_442SingleEffectOptions, BlizzardSpecter)
{
    const QStringList r = reasonsOf(
        "Name:Blizzard Specter\nManaCost:2 U B\nTypes:Snow Creature Specter\nPT:2/3\nK:Flying\n"
        "T:Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | CombatDamage$ True | Execute$ TrigCharm | "
        "TriggerZones$ Battlefield | TriggerDescription$ x\n"
        "SVar:TrigCharm:DB$ Charm | Choices$ DBBounce,DBDiscard\n"
        "SVar:DBBounce:DB$ ChangeZone | Origin$ Battlefield | Destination$ Hand | Hidden$ True | ChangeType$ "
        "Permanent.ControlledBy TriggeredTarget | ChangeNum$ 1 | Chooser$ TriggeredTarget | Mandatory$ True\n"
        "SVar:DBDiscard:DB$ Discard | Defined$ TriggeredTarget | NumCards$ 1 | Mode$ TgtChoose\n");
    EXPECT_TRUE(r.isEmpty()) << r.join(',').toStdString();
}

TEST(T8_442SingleEffectOptions, CalmingVerse)
{
    const QStringList r =
        reasonsOf("Name:Calming Verse\nManaCost:3 G\nTypes:Sorcery\n"
                  "A:SP$ DestroyAll | ValidCards$ Enchantment.YouDontCtrl | SubAbility$ DBDestroyAll\n"
                  "SVar:DBDestroyAll:DB$ DestroyAll | ValidCards$ Enchantment.YouCtrl | ConditionPresent$ "
                  "Land.untapped+YouCtrl | "
                  "ConditionCompare$ GE1\n");
    EXPECT_TRUE(r.isEmpty()) << r.join(',').toStdString();
}

TEST(T8_442SingleEffectOptions, EmeriaShepherd)
{
    const QStringList r = reasonsOf(
        "Name:Emeria Shepherd\nManaCost:5 W W\nTypes:Creature Angel\nPT:4/4\nK:Flying\n"
        "T:Mode$ ChangesZone | TriggerZones$ Battlefield | Origin$ Any | Destination$ Battlefield | ValidCard$ "
        "Land.YouCtrl | Execute$ TrigChangeHand | OptionalDecider$ You | TriggerDescription$ x\n"
        "SVar:TrigChangeHand:DB$ ChangeZone | Origin$ Graveyard | Destination$ Hand | DestinationAlternative$ "
        "Battlefield | DestAltSVar$ TriggeredCard$Valid Plains | TgtPrompt$ Select | ValidTgts$ "
        "Permanent.YouOwn+nonLand\n");
    EXPECT_TRUE(r.isEmpty()) << r.join(',').toStdString();
}

TEST(T8_442SingleEffectOptions, ZukosConviction)
{
    const QStringList r = reasonsOf(
        "Name:Zuko's Conviction\nManaCost:B\nTypes:Instant\nK:Kicker:4\n"
        "A:SP$ ChangeZone | ValidTgts$ Creature.YouOwn | TgtPrompt$ Choose | Origin$ Graveyard | Destination$ Hand | "
        "DestinationAlternative$ Battlefield | DestAltSVar$ MANDATORY X | Tapped$ True\n"
        "SVar:X:Count$Kicked.1.0\n");
    EXPECT_TRUE(r.isEmpty()) << r.join(',').toStdString();
}
