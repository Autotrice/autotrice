// t8-791: Continuous grants of static abilities. Scripts are the real card scripts.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const char *script)
{
    const FaceSupport s = checkSupport(CardScript::parse(QString::fromUtf8(script)).faces[0]);
    QStringList out = s.vetoReasons;
    for (const AbilitySupport &a : s.abilities) {
        out.append(a.reasons);
    }
    for (const KeywordSupport &k : s.keywordLines) {
        out.append(k.reasons);
    }
    return out;
}

const char *kMonasterySiege =
    "Name:Monastery Siege\nManaCost:2 U\nTypes:Enchantment\nK:ETBReplacement:Other:SiegeChoice\n"
    "SVar:SiegeChoice:DB$ GenericChoice | Choices$ Khans,Dragons | Defined$ You | SetChosenMode$ True | AILogic$ Khans "
    "| ShowChoice$ ExceptSelf | SpellDescription$ As CARDNAME enters, choose Khans or Dragons.\n"
    "SVar:Khans:DB$ Nothing | SpellDescription$ Khans\nSVar:Dragons:DB$ Nothing | SpellDescription$ Dragons\n"
    "S:Mode$ Continuous | AffectedDefined$ Self | Affected$ Card.ChosenModeDragons | AddStaticAbility$ DragonsST | "
    "Description$ x\n"
    "SVar:DragonsST:Mode$ RaiseCost | ValidTarget$ You,Card.YouCtrl+inZoneBattlefield | Activator$ Opponent | Type$ "
    "Spell | Amount$ 2 | Secondary$ True | Description$ x\n";

const char *kZurgo =
    "Name:Zurgo\nManaCost:R W B\nTypes:Legendary Creature Orc Warrior\nPT:2/4\nK:Mobilize:2\n"
    "S:Mode$ Continuous | Affected$ Warrior.YouCtrl+token | AddStaticAbility$ NoSacEOT | Condition$ PlayerTurn | "
    "Phases$ End of Turn | Description$ x\n"
    "SVar:NoSacEOT:Mode$ CantSacrifice | ValidCard$ Card.Self | ActiveZones$ Battlefield | Description$ x\n";
} // namespace

TEST(T8_791, MonasterySiegeGrantedRaiseCostIsSupported)
{
    EXPECT_TRUE(reasonsOf(kMonasterySiege).isEmpty());
}

TEST(T8_791, GrantedCantSacrificeOnTheReceiverIsSupportedDuringAPhase)
{
    const QStringList r = reasonsOf(kZurgo);
    EXPECT_TRUE(r.isEmpty()) << "error: REASONS " << r.join("; ").toStdString();
}

TEST(T8_791, GrantedCantSacrificeNamingOtherPermanentsStaysManual)
{
    // Only the receiver reads the granted line, so a ValidCard$ other than Card.Self protects nothing.
    QString script = QString::fromUtf8(kZurgo);
    script.replace(QStringLiteral("ValidCard$ Card.Self"), QStringLiteral("ValidCard$ Creature.YouCtrl"));
    EXPECT_FALSE(reasonsOf(script.toUtf8().constData()).isEmpty());
}
