// DamageDone odd bodies: Bone Mask (dig-exile prevention), Dralnu (sacrifice that many), Goblin Bowling Team (dice).
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QString vetoes(const char *text)
{
    const CardScript s = CardScript::parse(QString::fromLatin1(text));
    return checkSupport(s.faces[0]).vetoReasons.join(QStringLiteral(" || "));
}

const char *kDralnu = "Name:Dralnu, Lich Lord\nManaCost:3 U B\nTypes:Legendary Creature Zombie Wizard\nPT:3/3\n"
                      "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Card.Self | ReplaceWith$ Sac\n"
                      "SVar:Sac:DB$ Sacrifice | Defined$ You | SacValid$ Permanent | Amount$ X\n"
                      "SVar:X:ReplaceCount$DamageAmount\n";

const char *kBoneMask =
    "Name:Bone Mask\nManaCost:4\nTypes:Artifact\n"
    "A:AB$ ChooseSource | Cost$ 2 T | Choices$ Card,Emblem | AILogic$ NeedsPrevention | SubAbility$ DBEffect\n"
    "SVar:DBEffect:DB$ Effect | ReplacementEffects$ RPreventNextFromSource | SubAbility$ DBCleanup | "
    "ConditionDefined$ ChosenCard | ConditionPresent$ Card,Emblem\n"
    "SVar:RPreventNextFromSource:Event$ DamageDone | ValidSource$ Card.ChosenCardStrict,Emblem.ChosenCard | "
    "ValidTarget$ You | ReplaceWith$ ExileFromLibInstead | PreventionEffect$ True\n"
    "SVar:ExileFromLibInstead:DB$ Dig | Defined$ You | DestinationZone$ Exile | DigNum$ X | ChangeNum$ All | "
    "SubAbility$ ExileEffect\n"
    "SVar:ExileEffect:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile\n"
    "SVar:X:ReplaceCount$DamageAmount\n"
    "SVar:DBCleanup:DB$ Cleanup | ClearChosenCard$ True\n";
} // namespace

TEST(T8831Odd, DralniSacrificeThatManyIsSupported)
{
    EXPECT_EQ(vetoes(kDralnu).toStdString(), "");
}

TEST(T8831Odd, SacrificeThatManyStillRefusesWhatTheHandlerCannotJudge)
{
    // A pick of another player's permanents, a literal-less amount and extra keys stay manual.
    QString other = QString::fromLatin1(kDralnu);
    other.replace(QStringLiteral("SacValid$ Permanent"), QStringLiteral("SacValid$ Permanent.YouDontCtrl"));
    EXPECT_NE(checkSupport(CardScript::parse(other).faces[0]).vetoReasons.size(), 0);
    for (const char *typed : {"Creature", "Land", "Artifact", "Enchantment", "Creature.YouCtrl"}) {
        QString t = QString::fromLatin1(kDralnu);
        t.replace(QStringLiteral("SacValid$ Permanent"), QStringLiteral("SacValid$ ") + QString::fromLatin1(typed));
        EXPECT_NE(checkSupport(CardScript::parse(t).faces[0]).vetoReasons.size(), 0) << typed;
    }
    QString random = QString::fromLatin1(kDralnu);
    random.replace(QStringLiteral("Amount$ X"), QStringLiteral("Amount$ X | Random$ True"));
    EXPECT_NE(checkSupport(CardScript::parse(random).faces[0]).vetoReasons.size(), 0);
    QString unbound = QString::fromLatin1(kDralnu);
    unbound.replace(QStringLiteral("SVar:X:ReplaceCount$DamageAmount"), QStringLiteral("SVar:X:Count$YourLife"));
    EXPECT_NE(checkSupport(CardScript::parse(unbound).faces[0]).vetoReasons.size(), 0);
}

TEST(T8831Odd, BoneMaskStatus)
{
    EXPECT_EQ(vetoes(kBoneMask).toStdString(), "");
}
