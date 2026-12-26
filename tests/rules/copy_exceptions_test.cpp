// W22-12 COPY-EXCEPTIONS: Clone NewName$ (also on an enters-as-a-copy line) and CopyPermanent RememberTokens$.
// GainThisAbility$ and a Clone Duration$ stay manual. Made-up lines.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/copy_spec.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
CopySpec parseLine(const QString &text, const QMap<QString, QString> &svars = {})
{
    CopySpec spec;
    EXPECT_TRUE(CopySpec::parse(ScriptAbility::parse(text), svars, spec)) << text.toStdString();
    return spec;
}

QStringList checkLine(const QString &text, const QMap<QString, QString> &svars = {})
{
    const ScriptAbility line = ScriptAbility::parse(text);
    return checkAbilityLink(line, false, &svars);
}
} // namespace

TEST(CopyNewName, CloneReadsALiteralName)
{
    const CopySpec s = parseLine("DB$ Clone | Choices$ Creature.Other | NewName$ Chameleon, Master of Disguise");
    EXPECT_TRUE(s.isSupported()) << s.unsupported.join(",").toStdString();
    EXPECT_EQ(s.newName, QString("Chameleon, Master of Disguise"));
    EXPECT_TRUE(checkLine("DB$ Clone | Choices$ Creature.Other | NewName$ Foo | AddTypes$ Legendary").isEmpty());
    // A chosen or computed name stays manual.
    EXPECT_EQ(parseLine("DB$ Clone | Choices$ Creature | NewName$ ChosenName").unsupported,
              (QStringList{"value:Clone.NewName"}));
    EXPECT_FALSE(parseLine("DB$ Clone | Choices$ Creature | NewName$ Count$Foo").isSupported());
    EXPECT_FALSE(parseLine("DB$ Clone | Choices$ Creature | NewName$ ").isSupported());
}

TEST(CopyNewName, NearMissesStayManual)
{
    // GainThisAbility$ needs the copy to carry the ability that made it: still manual.
    EXPECT_EQ(parseLine("DB$ Clone | Choices$ Creature | NewName$ Foo | GainThisAbility$ True").unsupported,
              (QStringList{"param:Clone.GainThisAbility"}));
    EXPECT_FALSE(checkLine("DB$ Clone | ValidTgts$ Creature | NewName$ Foo | GainThisAbility$ True").isEmpty());
    // A Clone that ends later than this turn must go back to what it was: a Duration$ the server can't end stays
    // manual with a reason (UntilEndOfTurn reverts at cleanup since #1160; UntilYourNextTurn is automated by #1550).
    EXPECT_TRUE(checkLine("DB$ Clone | ValidTgts$ Creature | NewName$ Foo | Duration$ UntilYourNextTurn").isEmpty());
    // #3682: UntilHostLeavesPlay is tied to the source.
    EXPECT_TRUE(checkLine("DB$ Clone | ValidTgts$ Creature | NewName$ Foo | Duration$ UntilHostLeavesPlay").isEmpty());
    EXPECT_FALSE(checkLine("DB$ Clone | ValidTgts$ Creature | NewName$ Foo | Duration$ UntilTargetedUntaps").isEmpty());
    // CopyPermanent keeps a literal NewName$ as a copy exception too.
    EXPECT_TRUE(parseLine("SP$ CopyPermanent | ValidTgts$ Creature | NewName$ Foo").isSupported());
    EXPECT_FALSE(parseLine("SP$ CopyPermanent | ValidTgts$ Creature | NewName$ ChosenName").isSupported());
}

TEST(CopyNewName, EntersAsACopyLineReadsTheName)
{
    CardFace face =
        CardScript::parse(
            "Name:Test Imitator\nManaCost:3 U\nTypes:Creature Shapeshifter\nPT:0/0\n"
            "K:ETBReplacement:Copy:DBCopy:Optional\n"
            "SVar:DBCopy:DB$ Clone | Choices$ Creature.Other | NewName$ Test Impostor | AddTypes$ Legendary\n")
            .faces.value(0);
    EtbCopySpec etb = EtbCopySpec::parse(face);
    EXPECT_TRUE(etb.isReadable()) << etb.unsupported.join(",").toStdString();
    EXPECT_EQ(etb.clone.newName, QString("Test Impostor"));
    // Near misses: GainThisAbility and Duration make the line unreadable.
    for (const char *extra : {"GainThisAbility$ True", "Duration$ UntilEndOfTurn"}) {
        face.svars.insert("DBCopy", QStringLiteral("DB$ Clone | Choices$ Creature.Other | NewName$ X | ") + extra);
        EXPECT_FALSE(EtbCopySpec::parse(face).isReadable()) << extra;
    }
}

TEST(CopyRememberTokens, ReadWhenNothingLaterReadsTheTokens)
{
    EXPECT_TRUE(parseLine("AB$ CopyPermanent | Cost$ R | Defined$ Self | RememberTokens$ True").isSupported());
    const CopySpec s = parseLine("AB$ CopyPermanent | Defined$ Self | RememberTokens$ True");
    EXPECT_TRUE(s.rememberTokens);
    // A chain that only forgets (Cleanup) reads nothing.
    const QMap<QString, QString> cleanupOnly{{"DBCleanup", "DB$ Cleanup | ClearRemembered$ True"}};
    EXPECT_TRUE(
        parseLine("SP$ CopyPermanent | ValidTgts$ Creature | RememberTokens$ True | SubAbility$ DBCleanup", cleanupOnly)
            .isSupported());
    EXPECT_TRUE(
        checkLine("SP$ CopyPermanent | ValidTgts$ Creature | RememberTokens$ True | SubAbility$ DBCleanup", cleanupOnly)
            .isEmpty());
}

TEST(CopyRememberTokens, ALaterLinkThatReadsThemStaysManual)
{
    const QMap<QString, QString> counters{{"DBCounter", "DB$ PutCounter | Defined$ Remembered | CounterType$ P1P1 | "
                                                        "CounterNum$ 2 | SubAbility$ DBCleanup"},
                                          {"DBCleanup", "DB$ Cleanup | ClearRemembered$ True"}};
    const QString head = "SP$ CopyPermanent | ValidTgts$ Creature | RememberTokens$ True | SubAbility$ DBCounter";
    // Counters put on the remembered tokens are read through a token group (automated by #1654).
    const CopySpec countersRead = parseLine(head, counters);
    EXPECT_TRUE(countersRead.unsupported.isEmpty()) << countersRead.unsupported.join(",").toStdString();
    EXPECT_TRUE(countersRead.tokensReadLater);
    EXPECT_TRUE(checkLine(head, counters).isEmpty());
    // So is a goad on them (#3035).
    const QMap<QString, QString> goad{{"DBGoad", "DB$ Goad | Defined$ Remembered"}};
    const QString goadHead = "SP$ CopyPermanent | ValidTgts$ Creature | RememberTokens$ True | SubAbility$ DBGoad";
    EXPECT_TRUE(parseLine(goadHead, goad).tokensReadLater);
    EXPECT_EQ(checkLine(goadHead, goad), QStringList{});
    // Any other link reading them stays manual.
    const QMap<QString, QString> tap{{"DBTap", "DB$ Tap | Defined$ Remembered"}};
    const QString tapHead = "SP$ CopyPermanent | ValidTgts$ Creature | RememberTokens$ True | SubAbility$ DBTap";
    EXPECT_EQ(parseLine(tapHead, tap).unsupported, (QStringList{"param:CopyPermanent.RememberTokens"}));
    EXPECT_FALSE(checkLine(tapHead, tap).isEmpty());
    // The reader may sit deeper in the chain, behind a link that reads nothing.
    const QMap<QString, QString> deep{{"DBDraw", "DB$ Draw | NumCards$ 1 | SubAbility$ DBTap"},
                                      {"DBTap", "DB$ Tap | Defined$ Remembered"}};
    EXPECT_FALSE(
        parseLine("SP$ CopyPermanent | Defined$ Self | RememberTokens$ True | SubAbility$ DBDraw", deep).isSupported());
    // A condition on the remembered tokens, a delayed trigger that remembers them, or a link the check can't read.
    const QMap<QString, QString> cond{{"DBDraw", "DB$ Draw | ConditionDefined$ Remembered | ConditionPresent$ Card"}};
    EXPECT_FALSE(
        parseLine("SP$ CopyPermanent | Defined$ Self | RememberTokens$ True | SubAbility$ DBDraw", cond).isSupported());
    const QMap<QString, QString> delayed{{"DBDel", "DB$ DelayedTrigger | RememberObjects$ Remembered | Mode$ Phase"}};
    EXPECT_FALSE(parseLine("SP$ CopyPermanent | Defined$ Self | RememberTokens$ True | SubAbility$ DBDel", delayed)
                     .isSupported());
    EXPECT_FALSE(
        parseLine("SP$ CopyPermanent | Defined$ Self | RememberTokens$ True | SubAbility$ Missing", {}).isSupported());
    // Without RememberTokens$ the same chain is not this check's business.
    EXPECT_TRUE(parseLine("SP$ CopyPermanent | Defined$ Self | SubAbility$ DBCounter", counters).isSupported());
}
