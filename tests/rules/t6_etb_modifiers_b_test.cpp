// T6-ETB-MODIFIERS-B: the copy exceptions a token copy or a Clone keeps, second pass: counters the new tokens enter
// with (WithCountersType$ / WithCountersAmount$) and static abilities granted to the copy (AddStaticAbilities$).
// Scripts are made-up cards.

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

const char *kBuff = "SVar:ConstructBuff:Mode$ Continuous | Affected$ Card.Self | AddPower$ 1\n";
} // namespace

// A token copy enters with the counters the line names; the amount defaults to one.
TEST(EtbModifiersB, CopyPermanentWithCountersIsSupported)
{
    EXPECT_TRUE(supported("CopyPermanent | ValidTgts$ Creature.YouCtrl | WithCountersType$ P1P1"));
    EXPECT_TRUE(supported("CopyPermanent | ValidTgts$ Creature.YouCtrl | WithCountersType$ P1P1 | WithCountersAmount$ 2"));
    const CopySpec one = parseLine("DB$ CopyPermanent | ValidTgts$ Creature.YouCtrl | WithCountersType$ P1P1");
    EXPECT_TRUE(one.isSupported()) << one.unsupported.join(",").toStdString();
    EXPECT_EQ(one.withCountersType, QStringLiteral("P1P1"));
    EXPECT_EQ(one.withCountersAmount, 1);
    const CopySpec two =
        parseLine("DB$ CopyPermanent | ValidTgts$ Creature.YouCtrl | WithCountersType$ P1P1 | WithCountersAmount$ 2");
    EXPECT_EQ(two.withCountersAmount, 2);
}

// A computed amount or a counter on something that is not a token copy stays manual.
TEST(EtbModifiersB, CopyPermanentWithCountersRefusesWhatItCannotRead)
{
    EXPECT_FALSE(supported("CopyPermanent | ValidTgts$ Creature.YouCtrl | WithCountersType$ P1P1 | "
                           "WithCountersAmount$ Y",
                           "SVar:Y:Count$Valid Creature.YouCtrl\n"));
    EXPECT_FALSE(supported("Clone | ValidTgts$ Creature.Other | WithCountersType$ P1P1"));
}

// AddStaticAbilities$ names an SVar holding a static ability line; the copy keeps it.
TEST(EtbModifiersB, AddStaticAbilitiesIsSupported)
{
    EXPECT_TRUE(supported("CopyPermanent | Defined$ Self | AddStaticAbilities$ ConstructBuff", kBuff));
    const CopySpec spec = parseLine("DB$ CopyPermanent | Defined$ Self | AddStaticAbilities$ ConstructBuff",
                                    {{QStringLiteral("ConstructBuff"),
                                      QStringLiteral("Mode$ Continuous | Affected$ Card.Self | AddPower$ 1")}});
    EXPECT_TRUE(spec.isSupported()) << spec.unsupported.join(",").toStdString();
    EXPECT_TRUE(spec.grantedAbility.contains(QStringLiteral("S:Mode$ Continuous")))
        << spec.grantedAbility.toStdString();
    // A Clone keeps it too (a card that becomes a copy of another creature).
    EXPECT_TRUE(supported("Clone | ValidTgts$ Creature.Other | SetPower$ 1 | SetToughness$ 4 | "
                          "AddStaticAbilities$ ConstructBuff | Duration$ UntilEndOfTurn",
                          kBuff));
}

// A name the face does not define, or a line that is not a static, stays manual.
TEST(EtbModifiersB, UnreadableAddStaticAbilitiesStaysManual)
{
    EXPECT_FALSE(supported("CopyPermanent | Defined$ Self | AddStaticAbilities$ Nope"));
    EXPECT_FALSE(supported("CopyPermanent | Defined$ Self | AddStaticAbilities$ NotAStatic",
                           "SVar:NotAStatic:DB$ Draw | Defined$ You | NumCards$ 1\n"));
    // A copied spell has no face to grant a static to.
    EXPECT_FALSE(supported("CopySpellAbility | ValidTgts$ Spell | TargetType$ Spell | AddStaticAbilities$ Buff",
                           kBuff));
}
