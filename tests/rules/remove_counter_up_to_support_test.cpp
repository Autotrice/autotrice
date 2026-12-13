// RemoveCounter | UpTo$ True: the support side. Ability lines are made up in Forge syntax. With FORGE_CARDSFOLDER set
// the five real sample scripts are also run through the support check.

#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList check(const char *line)
{
    return checkAbilityLink(ScriptAbility::parse(QString::fromLatin1(line)));
}
} // namespace

TEST(RemoveCounterUpTo, FixedNumberOfAnyOrOneKindIsSupported)
{
    EXPECT_EQ(check("SP$ RemoveCounter | ValidTgts$ Permanent | CounterType$ Any | CounterNum$ 5 | UpTo$ True"),
              QStringList{});
    EXPECT_EQ(check("SP$ RemoveCounter | ValidTgts$ Creature | CounterType$ Any | CounterNum$ 1 | UpTo$ True"),
              QStringList{});
    EXPECT_EQ(check("AB$ RemoveCounter | Cost$ T | ValidTgts$ Artifact | CounterType$ CHARGE | CounterNum$ 4 | "
                    "UpTo$ True"),
              QStringList{});
    EXPECT_EQ(check("DB$ RemoveCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 2 | UpTo$ True"),
              QStringList{});
}

TEST(RemoveCounterUpTo, OtherShapesStayManual)
{
    // Computed count, word counts, several targets and a remembered count.
    EXPECT_TRUE(check("SP$ RemoveCounter | ValidTgts$ Creature | CounterType$ Any | CounterNum$ X | UpTo$ True")
                    .contains(QStringLiteral("param:RemoveCounter.UpTo")));
    EXPECT_TRUE(check("SP$ RemoveCounter | ValidTgts$ Creature | CounterType$ Any | CounterNum$ All | UpTo$ True")
                    .contains(QStringLiteral("param:RemoveCounter.UpTo")));
    EXPECT_TRUE(check("SP$ RemoveCounter | ValidTgts$ Creature | CounterType$ P1P1 | CounterNum$ Any | UpTo$ True")
                    .contains(QStringLiteral("param:RemoveCounter.UpTo")));
    EXPECT_TRUE(check("SP$ RemoveCounter | ValidTgts$ Creature | TargetMax$ 2 | CounterType$ Any | CounterNum$ 2 | "
                      "UpTo$ True")
                    .contains(QStringLiteral("param:RemoveCounter.TargetMax")));
    EXPECT_TRUE(check("SP$ RemoveCounter | ValidTgts$ Creature | CounterType$ Any | CounterNum$ 2 | UpTo$ True | "
                      "RememberRemoved$ True")
                    .contains(QStringLiteral("param:RemoveCounter.UpTo")));
}

TEST(RemoveCounterUpTo, WithoutUpToIsUnchanged)
{
    // UpTo$ False is still refused as before, whatever the kind; the forms without UpTo keep their old verdicts.
    EXPECT_TRUE(check("SP$ RemoveCounter | ValidTgts$ Creature | CounterType$ Any | CounterNum$ 2 | UpTo$ False")
                    .contains(QStringLiteral("param:RemoveCounter.UpTo")));
    EXPECT_TRUE(check("SP$ RemoveCounter | ValidTgts$ Creature | CounterType$ P1P1 | CounterNum$ 2 | UpTo$ False")
                    .contains(QStringLiteral("param:RemoveCounter.UpTo")));
    EXPECT_EQ(check("SP$ RemoveCounter | ValidTgts$ Creature | CounterType$ P1P1 | CounterNum$ 2"), QStringList{});
    EXPECT_EQ(check("SP$ RemoveCounter | ValidTgts$ Creature | CounterType$ Any | CounterNum$ 2"), QStringList{});
}

TEST(RemoveCounterUpTo, SampleScripts)
{
    const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
    if (folder.isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    CardScriptLibrary library;
    ASSERT_GT(library.index(folder), 0);
    for (const char *name : {"Glissa Sunslayer", "Heartless Act", "Mabel, Bitter Recluse", "Render Inert",
                             "Gremlin Mine"}) {
        const auto found = library.find(QString::fromUtf8(name));
        ASSERT_TRUE(found) << name;
        const FaceSupport support = checkSupport(found.script->faces[0]);
        QStringList all;
        for (const AbilitySupport &a : support.abilities) {
            all.append(a.reasons);
        }
        std::cerr << name << ": " << all.join(", ").toStdString() << "\n";
        EXPECT_FALSE(all.contains(QStringLiteral("param:RemoveCounter.UpTo"))) << name;
    }
}
