// W21-3: Set P/T and color statics with timestamp ordering.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{

QStringList vetoReasons(const char *scriptText)
{
    const CardScript script = CardScript::parse(QString::fromLatin1(scriptText));
    return checkSupport(script.faces.value(0)).vetoReasons;
}

QStringList continuousReasons(const QString &line, const QMap<QString, QString> &svars = {}, const QString &pt = {})
{
    CardFace face;
    face.pt = pt;
    face.svars = svars;
    face.statics.append(ScriptAbility::parse(line));
    return checkSupport(face).vetoReasons;
}

} // namespace

TEST(StaticsSetPtColorSpecTest, SetPtFormsSupportedAndRefused)
{
    EXPECT_TRUE(
        continuousReasons(QStringLiteral("Mode$ Continuous | Affected$ Creature | SetPower$ 1 | SetToughness$ 1"))
            .isEmpty());
    EXPECT_TRUE(
        continuousReasons(QStringLiteral("Mode$ Continuous | AffectedDefined$ Equipped | SetPower$ 5")).isEmpty());
    EXPECT_TRUE(continuousReasons(
                    QStringLiteral("Mode$ Continuous | AffectedDefined$ Enchanted | SetToughness$ 4 | SetColor$ Blue"))
                    .isEmpty());
    EXPECT_TRUE(
        continuousReasons(QStringLiteral("Mode$ Continuous | AffectedDefined$ Self | Station$ 4 | SetPower$ 6 | "
                                         "SetToughness$ 6 | AddType$ Creature | AddKeyword$ Flying"))
            .isEmpty());
    EXPECT_TRUE(continuousReasons(
                    QStringLiteral("Mode$ Continuous | CharacteristicDefining$ True | SetPower$ X | SetColor$ All"),
                    {{QStringLiteral("X"), QStringLiteral("Count$Valid Creature.YouCtrl")}}, QStringLiteral("*/4"))
                    .isEmpty());

    const QStringList missingAffected =
        continuousReasons(QStringLiteral("Mode$ Continuous | SetPower$ 1 | SetToughness$ 1"));
    EXPECT_TRUE(missingAffected.contains(QStringLiteral("static:Continuous.no-Affected")));

    const QStringList cdaAdd =
        continuousReasons(QStringLiteral("Mode$ Continuous | CharacteristicDefining$ True | SetPower$ 2 | AddPower$ 1"),
                          {}, QStringLiteral("*/2"));
    EXPECT_TRUE(cdaAdd.contains(QStringLiteral("cda:param.AddPower")));

    const QStringList bogusKey =
        continuousReasons(QStringLiteral("Mode$ Continuous | Affected$ Creature | SetPower$ 1 | Bogus$ Foo"));
    EXPECT_TRUE(bogusKey.contains(QStringLiteral("static-param:Continuous.SetPower")));
}

TEST(StaticsSetPtColorSpecTest, SetColorFormsSupportedAndRefused)
{
    EXPECT_TRUE(vetoReasons("Name:Test Set Blue\nManaCost:1 U\nTypes:Enchantment\n"
                            "S:Mode$ Continuous | Affected$ Creature | SetColor$ Blue\n")
                    .isEmpty());
    EXPECT_TRUE(
        vetoReasons("Name:Test Set Pair\nManaCost:2\nTypes:Enchantment\n"
                    "S:Mode$ Continuous | Affected$ Creature | SetColor$ Blue & Red | IsPresent$ Artifact.YouCtrl\n")
            .isEmpty());
    EXPECT_TRUE(
        vetoReasons("Name:Test Set CDA\nManaCost:3\nTypes:Creature\nPT:2/2\n"
                    "S:Mode$ Continuous | CharacteristicDefining$ True | EffectZone$ Battlefield | SetColor$ All\n")
            .isEmpty());

    EXPECT_FALSE(vetoReasons("Name:Test Bad Color\nManaCost:1\nTypes:Enchantment\n"
                             "S:Mode$ Continuous | Affected$ Creature | SetColor$ Rainbow\n")
                     .isEmpty());
    // The colour walk reads EffectZone$ All (every zone it names); a zone it never walks stays manual.
    EXPECT_TRUE(vetoReasons("Name:Test NonCda EffZone\nManaCost:1\nTypes:Enchantment\n"
                            "S:Mode$ Continuous | Affected$ Creature | EffectZone$ All | SetColor$ Blue\n")
                    .isEmpty());
    EXPECT_FALSE(vetoReasons("Name:Test NonCda Hand EffZone\nManaCost:1\nTypes:Enchantment\n"
                             "S:Mode$ Continuous | Affected$ Creature | EffectZone$ Hand | SetColor$ Blue\n")
                     .isEmpty());
}

TEST(StaticsSetPtColorSpecTest, StandaloneAddColorFormsSupportedAndRefused)
{
    EXPECT_TRUE(continuousReasons(QStringLiteral("Mode$ Continuous | Affected$ Creature | AddColor$ Red")).isEmpty());
    EXPECT_TRUE(
        continuousReasons(QStringLiteral("Mode$ Continuous | Affected$ Creature | AddColor$ Blue & Red")).isEmpty());
    EXPECT_TRUE(
        continuousReasons(QStringLiteral("Mode$ Continuous | AffectedDefined$ Enchanted | AddColor$ Black")).isEmpty());
    EXPECT_TRUE(continuousReasons(QStringLiteral("Mode$ Continuous | AffectedDefined$ Self | AddColor$ ChosenColor | "
                                                 "Condition$ Threshold"))
                    .isEmpty());
    EXPECT_TRUE(continuousReasons(QStringLiteral("Mode$ Continuous | Affected$ Creature | AddColor$ All")).isEmpty());

    EXPECT_FALSE(
        continuousReasons(QStringLiteral("Mode$ Continuous | Affected$ Creature | AddColor$ Colorless")).isEmpty());
    EXPECT_FALSE(
        continuousReasons(QStringLiteral("Mode$ Continuous | Affected$ Creature | AddColor$ Purple")).isEmpty());
    EXPECT_FALSE(
        continuousReasons(QStringLiteral("Mode$ Continuous | Affected$ Creature | AddColor$ Red | AffectedZone$ Hand"))
            .isEmpty());
    // The standalone colour reader walks EffectZone$ All; a zone it never walks stays manual.
    EXPECT_TRUE(
        continuousReasons(QStringLiteral("Mode$ Continuous | Affected$ Creature | AddColor$ Red | EffectZone$ All"))
            .isEmpty());
    EXPECT_FALSE(continuousReasons(QStringLiteral("Mode$ Continuous | AddColor$ Red")).isEmpty());
    EXPECT_FALSE(
        continuousReasons(
            QStringLiteral("Mode$ Continuous | CharacteristicDefining$ True | Affected$ Card.Self | AddColor$ Red"))
            .isEmpty());
    // Mixed with AddPower / AddType stays manual until those readers parse AddColor$.
    EXPECT_FALSE(continuousReasons(
                     QStringLiteral("Mode$ Continuous | AffectedDefined$ Enchanted | AddPower$ -1 | AddColor$ Black"))
                     .isEmpty());
}

// J2d: a type-removing line that also sets a color and grants keywords/P-T runs as a whole.
TEST(StaticsSetPtColorSpecTest, TypeRemovalLineWithSetColorAndKeywordsIsSupported)
{
    EXPECT_TRUE(continuousReasons(QStringLiteral("Mode$ Continuous | AffectedDefined$ Equipped | Affected$ Creature | "
                                                 "AddPower$ 2 | AddToughness$ 2 | AddKeyword$ Intimidate | "
                                                 "AddType$ Zombie | RemoveCreatureTypes$ True | SetColor$ Black"))
                    .isEmpty());
    EXPECT_TRUE(continuousReasons(QStringLiteral("Mode$ Continuous | AffectedDefined$ Enchanted | AddKeyword$ Flying | "
                                                 "SetColor$ Blue"))
                    .isEmpty());
    // The color value still has to be a readable one.
    EXPECT_FALSE(
        continuousReasons(QStringLiteral("Mode$ Continuous | AffectedDefined$ Enchanted | AddKeyword$ Flying | "
                                         "SetColor$ Purple"))
            .isEmpty());
}

// J2d: `RemoveAllAbilities$ True` beside a same-line `AddAbility$` (Toxicrene, Imprisoned in the Moon): the grant
// survives its own line's removal, so the line runs when the granted ability is one the server reads.
TEST(StaticsSetPtColorSpecTest, RemoveAllAbilitiesWithSameLineAddAbilityIsSupported)
{
    const QMap<QString, QString> mana = {
        {"Mana", "AB$ Mana | Cost$ T | Produced$ Any | Amount$ 1 | SpellDescription$ Add one mana of any color."}};
    const QStringList plain = continuousReasons(
        QStringLiteral("Mode$ Continuous | Affected$ Land | AddAbility$ Mana | RemoveAllAbilities$ True"), mana);
    EXPECT_TRUE(plain.isEmpty()) << plain.join(',').toStdString();
    // AbilityGrant runs the granted mana ability; the type removal is judged by its own reader.
    EXPECT_TRUE(continuousReasons(QStringLiteral("Mode$ Continuous | AffectedDefined$ Enchanted | AddType$ Land | "
                                                 "RemoveCardTypes$ True | RemoveAllAbilities$ True | AddAbility$ Mana"),
                                  mana)
                    .isEmpty());
    // The granted line still has to be one the server runs.
    const QMap<QString, QString> bogus = {{"Mana", "AB$ Bogus | Cost$ T"}};
    EXPECT_FALSE(
        continuousReasons(
            QStringLiteral("Mode$ Continuous | Affected$ Land | AddAbility$ Mana | RemoveAllAbilities$ True"), bogus)
            .isEmpty());
    // SetName stays manual.
    EXPECT_FALSE(continuousReasons(QStringLiteral("Mode$ Continuous | Affected$ Land | AddAbility$ Mana | "
                                                  "RemoveAllAbilities$ True | SetName$ Sol Ring"),
                                   mana)
                     .isEmpty());
}
