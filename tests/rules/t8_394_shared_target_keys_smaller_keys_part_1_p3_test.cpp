// t8-394 part 3 (Shared target keys: smaller keys): a pick of a stack object with targets
// (`TargetType$ SpellAbility.numTargets GE1`, Wyll's Reversal) is read by the shared TargetType reader. Scripts are
// made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/target_spec.h>

using namespace rules;

namespace
{

QStringList reasonsOf(const QString &abilities)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:2 R\nTypes:Instant\n") + abilities;
    const FaceSupport support = checkSupport(CardScript::parse(text).faces[0]);
    return support.abilities.isEmpty() ? support.vetoReasons : support.abilities[0].reasons;
}

bool hasTargetTypeReason(const QStringList &reasons)
{
    for (const QString &reason : reasons) {
        if (reason.endsWith(QLatin1String(".TargetType"))) {
            return true;
        }
    }
    return false;
}

// The rest of the card, as on the real one: a die roll whose results change the targets of the picked object.
const QString kBody = QStringLiteral(
    " | SubAbility$ RollD20 | StackDescription$ {p:You} chooses {s:Targeted}. | SpellDescription$ Choose target "
    "spell or ability with one or more targets.\n"
    "SVar:RollD20:DB$ RollDice | Sides$ 20 | Modifier$ Y | ResultSubAbilities$ 1-14:ChooseNew,Else:ChooseAndCopy | "
    "StackDescription$ SpellDescription | SpellDescription$ Roll a d20 and add the greatest power among creatures you "
    "control.\n"
    "SVar:ChooseNew:DB$ ChangeTargets | Defined$ Targeted | Optional$ True | SpellDescription$ 1-14 VERT You may "
    "choose new targets for that spell or ability.\n"
    "SVar:ChooseAndCopy:DB$ ChangeTargets | Defined$ Targeted | Optional$ True | SubAbility$ DBCopy | "
    "SpellDescription$ 15+ VERT You may choose new targets for that spell or ability.\n"
    "SVar:DBCopy:DB$ CopySpellAbility | Defined$ Targeted | Controller$ You | MayChooseTarget$ True\n"
    "SVar:Y:Count$Valid Creature.YouCtrl$GreatestCardPower");

} // namespace

TEST(SharedTargetKeysSmallerP3, StackObjectWithTargetsIsRead)
{
    const QString line = QStringLiteral(
        "A:SP$ TargetOnly | TargetType$ SpellAbility.numTargets GE1 | TgtZone$ Stack | ValidTgts$ Card,Emblem | "
        "TgtPrompt$ Select target spell or ability with one or more targets");
    const QStringList reasons = reasonsOf(line + kBody);
    EXPECT_FALSE(hasTargetTypeReason(reasons)) << reasons.join(",").toStdString();
}

TEST(SharedTargetKeysSmallerP3, OtherStackObjectShapesStayManual)
{
    // Only the bare spell-or-ability-with-targets shape is enforced; a controller word or a spell selector is not.
    for (const QString type : {QStringLiteral("SpellAbility.numTargets GE1.YouCtrl"),
                               QStringLiteral("Spell.numTargets GE1"), QStringLiteral("SpellAbility.numTargets GE2"),
                               QStringLiteral("SpellAbility.singleTarget")}) {
        const QStringList reasons = reasonsOf(QStringLiteral("A:SP$ TargetOnly | TargetType$ %1 | TgtZone$ Stack | "
                                                             "ValidTgts$ Card,Emblem")
                                                  .arg(type) +
                                              kBody);
        EXPECT_TRUE(reasons.contains(QStringLiteral("param:TargetOnly.TargetType")))
            << type.toStdString() << ": " << reasons.join(",").toStdString();
    }
    // Not a stack pick at all.
    const QStringList notStack = reasonsOf(
        QStringLiteral("A:SP$ TargetOnly | TargetType$ SpellAbility.numTargets GE1 | ValidTgts$ Creature") + kBody);
    EXPECT_TRUE(notStack.contains(QStringLiteral("param:TargetOnly.TargetType"))) << notStack.join(",").toStdString();
}

TEST(SharedTargetKeysSmallerP3, TargetCountWordFiltersByArrowCount)
{
    StackTargetKinds::Options options;
    options.spellAbilityBase = true;
    options.minTargets = true;
    const StackTargetKinds kinds = StackTargetKinds::parse(QStringLiteral("SpellAbility.numTargets GE1"), options);
    ASSERT_TRUE(kinds.isSupported());
    StackTargetFacts facts;
    facts.kind = QStringLiteral("Activated");
    facts.targetCount = 0;
    EXPECT_FALSE(targetTypeMatches(kinds, facts));
    facts.targetCount = 2;
    EXPECT_TRUE(targetTypeMatches(kinds, facts));
    // Without the option the word is not read.
    EXPECT_FALSE(StackTargetKinds::parse(QStringLiteral("SpellAbility.numTargets GE1"), StackTargetKinds::Options{
                                                                                          true, false, false, false})
                     .isSupported());
}
