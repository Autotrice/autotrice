// Reads Forge scripts from FORGE_CARDSFOLDER at runtime and is skipped when it is unset. Indexing the whole
// folder takes minutes, so this lives apart from replacement_spec_test.
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

/// Webatrice #94: the real "enters tapped unless you have two or more opponents" lands read as an opponent-count
/// enters-tapped replacement the server applies, and their mana ability is a plain supported one. No real land adds
/// a counted amount of mana by the number of opponents, so these are the opponent-count lands.
TEST(ReplacementSpecCorpus, OpponentCountLandsAreSupported)
{
    const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
    if (folder.isEmpty()) {
        GTEST_SKIP() << "set FORGE_CARDSFOLDER to read real scripts";
    }
    CardScriptLibrary library;
    ASSERT_GT(library.index(folder), 0);
    int checked = 0;
    for (const QString &name : {"Bountiful Promenade", "Spectator Seating", "Undergrowth Stadium", "Morphic Pool",
                                "Luxury Suite", "Sea of Clouds", "Spire Garden", "Training Center", "Vault of Champions",
                                "Rejuvenating Springs"}) {
        const auto lookup = library.find(name);
        ASSERT_TRUE(lookup) << name.toStdString();
        const CardFace &f = lookup.script->faces[lookup.face];
        ASSERT_EQ(f.replacements.size(), 1) << name.toStdString();
        const ReplacementSpec spec = ReplacementSpec::parse(f, f.replacements[0]);
        EXPECT_EQ(spec.kind, ReplacementSpec::SelfEntersTapped) << name.toStdString();
        EXPECT_EQ(spec.enterTapped.mode, ReplacementSpec::EnterTapped::ConditionOpponents) << name.toStdString();
        EXPECT_FALSE(checkSupport(f).vetoed) << name.toStdString();
        ++checked;
    }
    EXPECT_EQ(checked, 10);
}
