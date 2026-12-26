// Braids, Arisen Nightmare: an end-step sacrifice, then a per-opponent optional sacrifice of a card sharing a type with
// it.

#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

TEST(BraidsArisenNightmare, RealScriptIsSupported)
{
    const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
    if (folder.isEmpty()) {
        GTEST_SKIP() << "set FORGE_CARDSFOLDER to read real scripts";
    }
    CardScriptLibrary library;
    ASSERT_GT(library.index(folder), 0);
    const auto lookup = library.find(QStringLiteral("Braids, Arisen Nightmare"));
    ASSERT_TRUE(lookup);
    const FaceSupport support = checkSupport(lookup.script->faces[lookup.face]);
    ASSERT_FALSE(support.abilities.isEmpty());
    for (const AbilitySupport &a : support.abilities) {
        EXPECT_TRUE(a.supported) << a.source.toStdString() << ": " << a.reasons.join(',').toStdString();
    }
}
