// Source guard for links (#4656): server code reads a link through its family's spec and builds one with LinkBuilder,
// so a key is spelled in one place and no ability text is written and re-read.
#include "source_guard.h"

#include <gtest/gtest.h>

namespace
{
const QString kServer = QStringLiteral("libcockatrice_network");
const QString kEffects = QStringLiteral("libcockatrice_rules/libcockatrice/rules/effects");
} // namespace

TEST(LinkParamGuard, ServerReadsKeysThroughASpec)
{
    const QRegularExpression read(QStringLiteral("link\\.(param|has)\\("));
    EXPECT_EQ(sourceMatches(kServer, read), QStringList());
    EXPECT_EQ(sourceMatches(kEffects, read), QStringList());
}

TEST(LinkParamGuard, ServerSpellsNoKeyOnAnyScriptLine)
{
    // A trigger, static or replacement line is read through a spec too, whatever the variable is called. LinkBuilder
    // writes take plain literals, so they do not match.
    const QRegularExpression read(QStringLiteral("(\\.|->)(param|has)\\(\\s*(QStringLiteral|QLatin1String)\\b"));
    EXPECT_EQ(sourceMatches(kServer, read), QStringList());
}

TEST(LinkParamGuard, NamedIsForComputedKeysOnly)
{
    const QRegularExpression literal(
        QStringLiteral("\\.(named|hasNamed)\\(\\s*((QStringLiteral|QLatin1String)\\(\\s*)?\""));
    EXPECT_EQ(sourceMatches(kServer, literal), QStringList());
    EXPECT_EQ(sourceMatches(kEffects, literal), QStringList());
}

TEST(LinkParamGuard, ServerWritesNoAbilityText)
{
    const QRegularExpression text(QStringLiteral("\"(DB|SP|AB)\\$ "));
    EXPECT_EQ(sourceMatches(kServer, text), QStringList());
}

TEST(LinkParamGuard, LinkBuilderDoesNotConcatenateOrReparse)
{
    const QDir repo(QStringLiteral(COCKATRICE_SOURCE_DIR));
    static const QRegularExpression comment(QStringLiteral("//[^\\n]*|/\\*[\\s\\S]*?\\*/"));
    const QRegularExpression forbiddenConcat(QStringLiteral("\"(DB|SP|AB)\\$ |\"\\$ \"|\" \\| \""));
    const QRegularExpression forbiddenParse(QStringLiteral("ScriptAbility::parse\\("));
    for (const char *rel : {"libcockatrice_rules/libcockatrice/rules/link_builder.h",
                            "libcockatrice_rules/libcockatrice/rules/link_builder.cpp"}) {
        QFile file(repo.absoluteFilePath(QString::fromLatin1(rel)));
        ASSERT_TRUE(file.open(QIODevice::ReadOnly)) << rel;
        QString text = QString::fromUtf8(file.readAll());
        text.remove(comment);
        EXPECT_FALSE(forbiddenConcat.match(text).hasMatch()) << rel;
        EXPECT_FALSE(forbiddenParse.match(text).hasMatch()) << rel;
    }
}
