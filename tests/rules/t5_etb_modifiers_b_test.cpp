// T5A-ETB-MODIFIERS-B: CopyPermanent and Clone read the copy exceptions AddTriggers$, AddSVars$ (and AddAbilities$)
// into the copy's granted ability text, which the server merges into the copy's face; Dig keeps reading the entering
// state it already applies. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/copy_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
const char *kBase = "Name:Modifier Test\nManaCost:1\nTypes:Creature Human\nPT:1/1\n";

bool supported(const QString &ability, const QString &extra = QString())
{
    const QString text = QString::fromLatin1(kBase) + QStringLiteral("A:SP$ ") + ability + QLatin1Char('\n') + extra;
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}

CopySpec parseLine(const QString &abilityText, const QMap<QString, QString> &svars = {})
{
    CopySpec spec;
    EXPECT_TRUE(CopySpec::parse(ScriptAbility::parse(abilityText), svars, spec)) << abilityText.toStdString();
    return spec;
}

// The granted trigger a token copy keeps: a "when this enters" trigger running a second SVar.
const char *kGrantedTrigger =
    "SVar:TrigEnter:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
    "Execute$ TrigEnterBis\n"
    "SVar:TrigEnterBis:DB$ Draw | Defined$ You | NumCards$ 1\n";

// A granted activated ability: the Food sacrifice the token keeps.
const char *kGrantedAbility =
    "SVar:FoodSac:AB$ GainLife | Cost$ 2 T Sac<1/CARDNAME/this artifact> | Defined$ You | LifeAmount$ 3\n";
} // namespace

// CopyPermanent keeps the triggers its AddTriggers$ names and the SVars they run.
TEST(EtbModifiersB, CopyPermanentAddTriggersIsSupported)
{
    EXPECT_TRUE(supported("CopyPermanent | Defined$ Self | AddTriggers$ TrigEnter | AddSVars$ TrigEnter,TrigEnterBis",
                          kGrantedTrigger));
    const QMap<QString, QString> svars{
        {QStringLiteral("TrigEnter"), QStringLiteral("Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | "
                                                     "ValidCard$ Card.Self | Execute$ TrigEnterBis")},
        {QStringLiteral("TrigEnterBis"), QStringLiteral("DB$ Draw | Defined$ You | NumCards$ 1")}};
    const CopySpec spec = parseLine(
        "DB$ CopyPermanent | Defined$ Self | AddTriggers$ TrigEnter | AddSVars$ TrigEnter,TrigEnterBis", svars);
    EXPECT_TRUE(spec.isSupported()) << spec.unsupported.join(",").toStdString();
    EXPECT_TRUE(spec.grantedAbility.contains(QStringLiteral("T:Mode$ ChangesZone")))
        << spec.grantedAbility.toStdString();
    EXPECT_TRUE(spec.grantedAbility.contains(QStringLiteral("SVar:TrigEnterBis:")))
        << spec.grantedAbility.toStdString();
}

// Clone keeps them too (a card that becomes a copy).
TEST(EtbModifiersB, CloneAddTriggersIsSupported)
{
    EXPECT_TRUE(supported("Clone | Choices$ Creature.Other | AddTriggers$ TrigEnter | AddSVars$ TrigEnter,TrigEnterBis",
                          kGrantedTrigger));
    const CopySpec spec =
        parseLine("DB$ Clone | Choices$ Creature.Other | AddTriggers$ TrigEnter | AddSVars$ TrigEnter", {});
    EXPECT_TRUE(spec.unsupported.contains(QStringLiteral("value:Clone.AddSVars"))) // no such SVar on the face
        << spec.unsupported.join(",").toStdString();
}

// AddAbilities$ names a whole ability line (an activated ability of the copy).
TEST(EtbModifiersB, CopyPermanentAddAbilitiesIsSupported)
{
    EXPECT_TRUE(supported("CopyPermanent | Defined$ Self | AddAbilities$ FoodSac", kGrantedAbility));
    const QMap<QString, QString> svars{
        {QStringLiteral("FoodSac"), QStringLiteral("AB$ GainLife | Defined$ You | LifeAmount$ 3")}};
    const CopySpec spec = parseLine("DB$ CopyPermanent | Defined$ Self | AddAbilities$ FoodSac", svars);
    EXPECT_TRUE(spec.isSupported()) << spec.unsupported.join(",").toStdString();
    EXPECT_TRUE(spec.grantedAbility.contains(QStringLiteral("AB$ GainLife"))) << spec.grantedAbility.toStdString();
}

// A name the face does not define, or an AddTriggers$ SVar that is not a trigger, stays manual.
TEST(EtbModifiersB, UnreadableGrantedModifiersStayManual)
{
    EXPECT_FALSE(supported("CopyPermanent | Defined$ Self | AddTriggers$ Nope"));
    EXPECT_FALSE(supported("CopyPermanent | Defined$ Self | AddTriggers$ TrigEnter | AddSVars$ Nope", kGrantedTrigger));
    EXPECT_FALSE(supported("CopyPermanent | Defined$ Self | AddTriggers$ NotATrigger",
                           "SVar:NotATrigger:DB$ Draw | Defined$ You | NumCards$ 1\n"));
    EXPECT_FALSE(supported("CopyPermanent | Defined$ Self | AddTriggers$ NotAStatic",
                           "SVar:NotAStatic:Mode$ Continuous | Affected$ Card.Self | AddPower$ 1\n"));
    // AddAbilities$ takes an activated ability, not a sub-ability.
    EXPECT_FALSE(supported("CopyPermanent | Defined$ Self | AddAbilities$ Sub",
                           "SVar:Sub:DB$ Draw | Defined$ You | NumCards$ 1\n"));
    // AddSVars$ alone names nothing that runs them.
    EXPECT_FALSE(supported("CopyPermanent | Defined$ Self | AddSVars$ TrigEnterBis", kGrantedTrigger));
}

// A trigger named by both AddTriggers$ and AddSVars$ is granted once.
TEST(EtbModifiersB, GrantedTriggerIsNotDuplicated)
{
    const QMap<QString, QString> svars{
        {QStringLiteral("TrigEnter"), QStringLiteral("Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | "
                                                     "ValidCard$ Card.Self | Execute$ TrigEnterBis")},
        {QStringLiteral("TrigEnterBis"), QStringLiteral("DB$ Draw | Defined$ You | NumCards$ 1")}};
    // #2252: a granted trigger must also carry the SVar it executes (TrigEnterBis), or it is refused.
    const CopySpec spec = parseLine("DB$ CopyPermanent | Defined$ Self | AddTriggers$ TrigEnter | "
                                    "AddSVars$ TrigEnter,TrigEnter,TrigEnterBis",
                                    svars);
    EXPECT_TRUE(spec.isSupported()) << spec.unsupported.join(",").toStdString();
    EXPECT_EQ(spec.grantedAbility.count(QStringLiteral("T:Mode$ ChangesZone")), 1) << spec.grantedAbility.toStdString();
    EXPECT_EQ(spec.grantedAbility.count(QStringLiteral("SVar:TrigEnter:")), 1) << spec.grantedAbility.toStdString();
}

// GainThisAbility$ keeps the trigger that runs the line, and AddTriggers$ the trigger it grants.
TEST(EtbModifiersB, CloneGainThisAbilityKeepsItsAddTriggers)
{
    const QString line = QStringLiteral("DB$ Clone | ValidTgts$ Creature.Other+YouCtrl | AddTriggers$ TrigDamage | "
                                        "AddSVars$ TrigDamage,TrigEnergy | GainThisAbility$ True");
    const QMap<QString, QString> svars{
        {QStringLiteral("TrigCopy"), line},
        {QStringLiteral("TrigDamage"), QStringLiteral("Mode$ DamageDone | ValidSource$ Card.Self | "
                                                      "ValidTarget$ Player | Execute$ TrigEnergy")},
        {QStringLiteral("TrigEnergy"), QStringLiteral("DB$ Draw | Defined$ You | NumCards$ 1")}};
    const CopySpec spec = parseLine(line, svars);
    EXPECT_TRUE(spec.isSupported()) << spec.unsupported.join(",").toStdString();
    EXPECT_TRUE(spec.gainThisAbility);
    EXPECT_EQ(spec.grantedSelfSvar, QStringLiteral("TrigCopy"));
    EXPECT_TRUE(spec.grantedAbility.contains(QStringLiteral("T:Mode$ DamageDone")))
        << spec.grantedAbility.toStdString();
}

// The shape a real card uses: a trigger stored in an SVar, with the SVar it runs listed in AddSVars$.
TEST(EtbModifiersB, RealCardShapeIsSupported)
{
    const QString extra = QStringLiteral("SVar:X:Count$xPaid\n"
                                         "SVar:TrigFight:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | "
                                         "ValidCard$ Card.Self | Execute$ TrigFightBis\n"
                                         "SVar:TrigFightBis:DB$ Fight | Defined$ TriggeredCardLKICopy\n");
    EXPECT_TRUE(supported("CopyPermanent | ValidTgts$ Creature.YouCtrl | NumCopies$ X | AddTriggers$ TrigFight | "
                          "AddSVars$ TrigFight,TrigFightBis",
                          extra));
}

// A copied spell has no face to grant lines to: those keys stay manual there.
TEST(EtbModifiersB, CopySpellAbilityGrantedModifiersStayManual)
{
    EXPECT_FALSE(supported("CopySpellAbility | ValidTgts$ Spell | TargetType$ Spell | AddTriggers$ TrigEnter"));
    EXPECT_FALSE(supported("CopySpellAbility | ValidTgts$ Spell | TargetType$ Spell | AddAbilities$ FoodSac"));
}

// Dig puts the picked cards onto the battlefield tapped and attacking when it says so; attacking elsewhere is
// meaningless and stays manual.
TEST(EtbModifiersB, DigAttackingIsReadOnTheBattlefield)
{
    EXPECT_TRUE(supported("Dig | DigNum$ 6 | ChangeNum$ 1 | DestinationZone$ Battlefield | Tapped$ True | "
                          "Attacking$ True"));
    EXPECT_FALSE(supported("Dig | DigNum$ 3 | ChangeNum$ 1 | DestinationZone$ Hand | Attacking$ True"));
}
