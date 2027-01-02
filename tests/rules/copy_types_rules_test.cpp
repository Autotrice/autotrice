// CopyPermanent SetCreatureTypes$ / RemoveCardTypes$ / RemoveSubTypes$ and comma-separated SetColor$ (CR 707.9b).

#include <gtest/gtest.h>
#include <libcockatrice/rules/copy_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
CopySpec parseLine(const QString &abilityText)
{
    CopySpec spec;
    EXPECT_TRUE(CopySpec::parse(ScriptAbility::parse(abilityText), {}, spec)) << abilityText.toStdString();
    return spec;
}

bool supported(const QString &line)
{
    return checkAbilityLink(ScriptAbility::parse(line), false, nullptr).isEmpty();
}
} // namespace

TEST(CopyTypes, SetCreatureTypesIsRead)
{
    const CopySpec s = parseLine("DB$ CopyPermanent | Defined$ Remembered | SetPower$ 4 | SetToughness$ 4 | "
                                 "SetColor$ Black | SetCreatureTypes$ Zombie");
    EXPECT_TRUE(s.isSupported());
    EXPECT_TRUE(s.setsCreatureTypes);
    EXPECT_EQ(s.setCreatureTypes, QStringList{"Zombie"});
}

TEST(CopyTypes, RemoveFlagsAreRead)
{
    const CopySpec s = parseLine("AB$ CopyPermanent | Defined$ Targeted | AddTypes$ Creature & Dinosaur | "
                                 "RemoveCardTypes$ True | RemoveSubTypes$ True | ValidTgts$ Creature");
    EXPECT_TRUE(s.isSupported());
    EXPECT_TRUE(s.removeCardTypes);
    EXPECT_TRUE(s.removeSubTypes);
    EXPECT_EQ(s.addTypes, (QStringList{"Creature", "Dinosaur"}));
}

TEST(CopyTypes, CommaSeparatedColours)
{
    const CopySpec s = parseLine("AB$ CopyPermanent | ValidTgts$ Creature | SetColor$ Black,Green");
    EXPECT_TRUE(s.isSupported());
    EXPECT_EQ(s.setColors, (QStringList{"Black", "Green"}));
}

TEST(CopyTypes, ComputedValuesStayManual)
{
    EXPECT_FALSE(parseLine("SP$ CopyPermanent | ValidTgts$ Creature | SetCreatureTypes$ ChosenType").isSupported());
    EXPECT_FALSE(parseLine("SP$ CopyPermanent | ValidTgts$ Creature | RemoveCardTypes$ Maybe").isSupported());
    EXPECT_FALSE(parseLine("DB$ Clone | Choices$ Creature | SetCreatureTypes$ ChosenType").isSupported());
    EXPECT_FALSE(parseLine("DB$ Clone | Choices$ Creature | IntoPlayTapped$ Maybe").isSupported());
}

TEST(CopyTypes, EtbCloneExceptionsAreRead)
{
    CardFace face;
    face.keywords << "ETBReplacement:Copy:DBCopy:Optional";
    face.svars.insert("DBCopy", "DB$ Clone | Choices$ Creature.Other | AddTypes$ Artifact | NonLegendary$ True | "
                                "SetCreatureTypes$ Zombie | RemoveCardTypes$ True | RemoveSubTypes$ True | "
                                "SetColor$ Black | IntoPlayTapped$ True");
    EtbCopySpec s = EtbCopySpec::parse(face);
    EXPECT_TRUE(s.isReadable()) << s.unsupported.join(",").toStdString();
    EXPECT_TRUE(s.clone.nonLegendary);
    EXPECT_TRUE(s.clone.intoPlayTapped);
    EXPECT_TRUE(s.clone.removeCardTypes);
    EXPECT_TRUE(s.clone.removeSubTypes);
    EXPECT_EQ(s.clone.setCreatureTypes, QStringList{"Zombie"});

    // Still manual: another card, a computed power, an added ability, an unsupported choice zone.
    for (const char *line :
         {"DB$ Clone | Choices$ Creature | CloneTarget$ ParentTarget", "DB$ Clone | Choices$ Creature | SetPower$ X",
          "DB$ Clone | Choices$ Creature | AddAbilities$ ABMana",
          "DB$ Clone | Choices$ Land.Other | ChoiceZone$ Exile"}) {
        face.svars.insert("DBCopy", line);
        EXPECT_FALSE(EtbCopySpec::parse(face).isReadable()) << line;
    }
}

TEST(CopyTypes, SupportCheckAccepts)
{
    EXPECT_TRUE(supported("SP$ CopyPermanent | ValidTgts$ Creature | SetCreatureTypes$ Frog | SetColor$ Green"));
    EXPECT_TRUE(supported("SP$ CopyPermanent | ValidTgts$ Creature | AddTypes$ Artifact | RemoveCardTypes$ True"));
    EXPECT_FALSE(supported("DB$ Clone | Choices$ Creature.Other | IntoPlayTapped$ True"));
    const QStringList reasons = checkAbilityLink(
        ScriptAbility::parse("DB$ Clone | Choices$ Creature.Other | IntoPlayTapped$ True"), false, nullptr);
    EXPECT_TRUE(reasons.contains("param:Clone.IntoPlayTapped")) << reasons.join(",").toStdString();
}
