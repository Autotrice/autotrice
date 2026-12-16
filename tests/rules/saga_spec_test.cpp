// Scripts are made up in Forge syntax; no real card is copied. FORGE_CARDSFOLDER (optional) adds a count over
// the real cardsfolder.

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/rules/saga_spec.h>

using namespace rules;

namespace
{
SagaSpec parseScript(const char *text)
{
    const CardScript script = CardScript::parse(QString::fromUtf8(text));
    return SagaSpec::parse(script.faces.value(0));
}
} // namespace

TEST(SagaSpec, NotASagaIsNotPresent)
{
    const SagaSpec s = parseScript("Name:Bear\nTypes:Creature Bear\nK:Flying\nPT:2/2\n");
    EXPECT_FALSE(s.present);
    EXPECT_FALSE(s.isSupported());
}

TEST(SagaSpec, ThreeChapters)
{
    const SagaSpec s = parseScript("Name:Test Saga\nTypes:Enchantment Saga\nK:Chapter:3:DBOne,DBTwo,DBThree\n"
                                   "SVar:DBOne:DB$ Draw | NumCards$ 1\nSVar:DBTwo:DB$ GainLife | LifeAmount$ 2\n"
                                   "SVar:DBThree:DB$ Draw | NumCards$ 2\n");
    EXPECT_TRUE(s.isSupported());
    EXPECT_EQ(s.chapterCount, 3);
    EXPECT_EQ(s.chapterSVars, (QStringList{"DBOne", "DBTwo", "DBThree"}));
    EXPECT_FALSE(s.readAhead);
}

TEST(SagaSpec, ReadAheadAndRepeatedSVar)
{
    const SagaSpec s = parseScript("Name:Test Saga\nTypes:Enchantment Saga\nK:Read ahead\nK:Chapter:2:DBA,DBA\n"
                                   "SVar:DBA:DB$ Draw | NumCards$ 1\n");
    EXPECT_TRUE(s.isSupported());
    EXPECT_TRUE(s.readAhead);
    EXPECT_EQ(s.chapterSVars, (QStringList{"DBA", "DBA"}));
}

TEST(SagaSpec, GrantedReadAheadCountsOnlyOnASaga)
{
    const char *saga = "Name:Test Saga\nTypes:Enchantment Saga\nK:Chapter:1:DBA\nSVar:DBA:DB$ Draw | NumCards$ 1\n";
    EXPECT_FALSE(parseScript(saga).readAhead);
    CardScript script = CardScript::parse(QString::fromLatin1(saga));
    EXPECT_TRUE(
        SagaSpec::parse(script.faces.value(0), {QStringLiteral("Flying"), QStringLiteral("Read ahead")}).readAhead);
    EXPECT_FALSE(SagaSpec::parse(script.faces.value(0), {QStringLiteral("Flying")}).readAhead);
    CardScript plain = CardScript::parse(QStringLiteral("Name:Test Plain\nTypes:Creature Bear\n"));
    EXPECT_FALSE(SagaSpec::parse(plain.faces.value(0), {QStringLiteral("Read ahead")}).present);
}

TEST(SagaSpec, CountMismatchIsUnsupported)
{
    const SagaSpec s = parseScript("Name:S\nK:Chapter:3:DBA,DBB\nSVar:DBA:DB$ Draw\nSVar:DBB:DB$ Draw\n");
    EXPECT_TRUE(s.present);
    EXPECT_FALSE(s.isSupported());
    EXPECT_EQ(s.unsupported, (QStringList{"keyword:Chapter.svars"}));
}

TEST(SagaSpec, BadCountIsUnsupported)
{
    EXPECT_EQ(parseScript("Name:S\nK:Chapter:X:DBA\n").unsupported, (QStringList{"keyword:Chapter.count"}));
    EXPECT_EQ(parseScript("Name:S\nK:Chapter:0:DBA\n").unsupported, (QStringList{"keyword:Chapter.count"}));
    EXPECT_EQ(parseScript("Name:S\nK:Chapter\n").present, false);
}

TEST(SagaSpec, MissingSVarIsUnsupported)
{
    const SagaSpec s = parseScript("Name:S\nK:Chapter:2:DBA,DBB\nSVar:DBA:DB$ Draw\n");
    EXPECT_FALSE(s.isSupported());
    EXPECT_EQ(s.unsupported, (QStringList{"keyword:Chapter.svar-missing"}));
}

TEST(SagaSpec, EmptyNameAndDuplicateKeyword)
{
    EXPECT_EQ(parseScript("Name:S\nK:Chapter:2:DBA,\nSVar:DBA:DB$ Draw\n").unsupported,
              (QStringList{"keyword:Chapter.svars"}));
    EXPECT_EQ(parseScript("Name:S\nK:Chapter:1:DBA\nK:Chapter:1:DBA\nSVar:DBA:DB$ Draw\n").unsupported,
              (QStringList{"keyword:Chapter.duplicate"}));
}

TEST(SagaSpec, RealCardsfolderCount)
{
    const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
    if (folder.isEmpty()) {
        GTEST_SKIP() << "set FORGE_CARDSFOLDER to count real Sagas";
    }
    int sagas = 0, supported = 0;
    QDirIterator it(folder, {"*.txt"}, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        QFile f(it.next());
        if (!f.open(QIODevice::ReadOnly)) {
            continue;
        }
        const CardScript script = CardScript::parse(QString::fromUtf8(f.readAll()));
        for (const CardFace &face : script.faces) {
            const SagaSpec s = SagaSpec::parse(face);
            if (s.present) {
                ++sagas;
                supported += s.isSupported() ? 1 : 0;
            }
        }
    }
    std::cout << "SagaSpec: " << sagas << " Saga faces, " << supported << " parsed cleanly\n";
    EXPECT_GT(sagas, 0);
    EXPECT_EQ(sagas, supported);
}
