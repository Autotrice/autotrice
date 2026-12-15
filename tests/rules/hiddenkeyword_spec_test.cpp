// Continuous AddHiddenKeyword$ beside additive P/T, and "can only attack alone": the forms Errantry and
// Gift of the Deity use. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/combat_restriction.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
using R = CombatRestriction;

FaceSupport supportOf(const char *staticLine)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Enchantment Aura\nK:Enchant:Creature\nS:") +
                         QString::fromLatin1(staticLine) + QLatin1Char('\n');
    return checkSupport(CardScript::parse(text).faces[0]);
}

/// The veto reasons joined, or an empty string when the line is automated.
std::string why(const char *staticLine)
{
    const FaceSupport support = supportOf(staticLine);
    if (support.vetoed) {
        return support.vetoReasons.join(',').toStdString() + " (vetoed)";
    }
    return std::string();
}

R parse(const char *line)
{
    return R::parse(ScriptAbility::parse(QString::fromLatin1(line)));
}
} // namespace

TEST(HiddenkeywordSpecTest, OnlyAttackAloneIsARestriction)
{
    const R r = parse("Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | AddPower$ 3 | "
                      "AddHiddenKeyword$ CARDNAME can only attack alone.");
    EXPECT_EQ(r.kind, R::OnlyAttackAlone);
    EXPECT_TRUE(r.isSupported()) << r.reasons.join(",").toStdString();
}

TEST(HiddenkeywordSpecTest, ErrantryFormIsSupported)
{
    EXPECT_EQ(why("Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | AddPower$ 3 | "
                  "AddHiddenKeyword$ CARDNAME can only attack alone. | Description$ x"),
              "");
}

TEST(HiddenkeywordSpecTest, GiftOfTheDeityFormIsSupported)
{
    EXPECT_EQ(why("Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature.Green | AddPower$ 1 | "
                  "AddToughness$ 1 | AddHiddenKeyword$ All creatures able to block CARDNAME do so. | "
                  "Description$ x"),
              "");
    const R r = parse("Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature.Green | AddPower$ 1 | "
                      "AddToughness$ 1 | AddHiddenKeyword$ All creatures able to block CARDNAME do so.");
    EXPECT_EQ(r.kind, R::AllMustBlock);
    EXPECT_TRUE(r.isSupported()) << r.reasons.join(",").toStdString();
}

TEST(HiddenkeywordSpecTest, AloneWithoutPowerAlsoSupported)
{
    EXPECT_EQ(why("Mode$ Continuous | Affected$ Creature.YouCtrl | AddHiddenKeyword$ CARDNAME can only attack "
                  "alone."),
              "");
}

TEST(HiddenkeywordSpecTest, UnreadPowerOrOtherKeysStayManual)
{
    // An amount the server can't compute, or a base-P/T set, keeps the line refused.
    EXPECT_NE(why("Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | AddPower$ X | "
                  "AddHiddenKeyword$ CARDNAME can only attack alone."),
              "");
    EXPECT_NE(why("Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | AddType$ Artifact | "
                  "AddHiddenKeyword$ CARDNAME can only attack alone."),
              "");
    EXPECT_NE(why("Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | AddAbility$ Foo | "
                  "AddHiddenKeyword$ CARDNAME can only attack alone."),
              "");
}

TEST(HiddenkeywordSpecTest, UnknownHiddenKeywordsStayManual)
{
    EXPECT_NE(why("Mode$ Continuous | Affected$ Creature | AddPower$ 1 | AddHiddenKeyword$ This card doesn't "
                  "untap during your next untap step."),
              "");
    EXPECT_NE(why("Mode$ Continuous | Affected$ Creature | AddHiddenKeyword$ CARDNAME can only attack alone "
                  "and flies."),
              "");
    EXPECT_EQ(parse("Mode$ Continuous | Affected$ Creature | AddPower$ 1 | AddHiddenKeyword$ CARDNAME count as "
                    "Flame Burst.")
                  .kind,
              R::None);
}

TEST(HiddenkeywordSpecTest, ConditionAndOtherZonesStayManual)
{
    EXPECT_NE(why("Mode$ Continuous | Affected$ Creature | AddPower$ 1 | AddHiddenKeyword$ CARDNAME can only "
                  "attack alone. | Condition$ Nonsense"),
              "");
    EXPECT_NE(why("Mode$ Continuous | Affected$ Creature | AddPower$ 1 | AddHiddenKeyword$ CARDNAME can only "
                  "attack alone. | AffectedZone$ Graveyard"),
              "");
}
