// The KeywordRegistry owns the keyword families (#4656): their status, expansion and diagnosis.
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/keyword_automation.h>
#include <libcockatrice/rules/keyword_registry.h>

using namespace rules;

TEST(KeywordRegistry, EveryFamilyComplete)
{
    const KeywordRegistry &registry = KeywordRegistry::instance();
    for (const KeywordEntry &entry : registry.entries()) {
        const KeywordAutomation &row = entry.automation;
        EXPECT_FALSE(row.family.isEmpty());
        EXPECT_EQ(registry.find(row.family), &entry) << "two rows for " << row.family.toStdString();
        if (row.kind == KeywordKind::Manual || row.kind == KeywordKind::Partly) {
            EXPECT_FALSE(row.hint.isEmpty()) << row.family.toStdString() << " says nothing to do by hand";
        }
    }
}

TEST(KeywordRegistry, NoOrphanAutomationRows)
{
    const KeywordRegistry &registry = KeywordRegistry::instance();
    qsizetype listed = 0;
    for (const KeywordEntry &entry : registry.entries()) {
        listed += entry.listed ? 1 : 0;
        // A family with no status row exists only because code expands or checks it.
        EXPECT_TRUE(entry.listed || !entry.expanders.isEmpty() || !entry.diagnosers.isEmpty())
            << entry.automation.family.toStdString();
    }
    EXPECT_EQ(listed, keywordAutomationTable().size());
    for (const KeywordAutomation &row : keywordAutomationTable()) {
        EXPECT_NE(registry.find(row.family), nullptr) << row.family.toStdString();
    }
    for (const KeywordPass &pass : registry.passes()) {
        for (const QString &family : pass.families) {
            EXPECT_NE(registry.find(family), nullptr) << pass.name << ": " << family.toStdString();
        }
    }
    for (const KeywordCheck &check : registry.checks()) {
        for (const QString &family : check.families) {
            EXPECT_NE(registry.find(family), nullptr) << check.name << ": " << family.toStdString();
        }
    }
}

// The first check that claims a `K:` line wins, so the order is behaviour.
TEST(KeywordRegistry, FindOrderMatchesOldChain)
{
    QStringList names;
    for (const KeywordCheck &check : KeywordRegistry::instance().checks()) {
        names << QString::fromLatin1(check.name);
    }
    const QString expected = QStringLiteral(
        "Enchant EquipShape Equip Morph AltCast ETBReplacement EtbOtherCounter EtbPrepared EtbChoose Evoke Overload "
        "Awaken Exploit Fabricate Champion CumulativeUpkeep Echo Vanishing Affinity Undaunted Convoke Suspend "
        "Reconfigure Ninjutsu Replicate RepeatedCost AnnouncedCost Storm Demonstrate Devoid Mobilize StickerSheet "
        "RollAdjust Firebending PartnerWith CombatSentence DamageAssignmentSentence Prowess Exalted Enlist Bushido "
        "Rampage Flanking Provoke StartYourEngines Crew Saddle Outlast Ward Station Craft Soulbond Ripple Cascade "
        "Rebound Paradigm Epic Cipher Devour Amplify Backup Protection EtbCounter LevelUp Scavenge Embalm Specialize "
        "Class Landwalk Annihilator DoubleTeam Myriad Persist Afterlife Recover UmbraArmor Riot Tribute Unleash "
        "Hideaway Haunt Ingest Evolve Bloodthirst Modular CastForCost Encore AlternateAdditionalCost MayFlashSac "
        "MayFlashCost Compleated CombatText Ascend Companion Bargain Casualty Teamwork Dredge Assist Spree");
    EXPECT_EQ(names, expected.split(QLatin1Char(' ')));
}

// What an expander writes can't collide with a card's own SVar, which is why it carries the prefix.
TEST(KeywordRegistry, ExpandWritesOnlyPrefixedSVars)
{
    const QString script =
        QStringLiteral("Name:Sample\nManaCost:2 G\nTypes:Creature Elf\nPT:2/2\nK:Evoke:G\nK:Blitz:1 G\nK:Dash:1 G\n"
                       "K:Fabricate:2\nK:Exploit\nK:Echo:1 G\nK:Vanishing:2\nK:Persist\nK:Afterlife:1\nK:Encore:3 G\n"
                       "K:Cumulative upkeep:1\nK:Soulshift:3\nK:Scavenge:3 G\nK:Ninjutsu:1 G\nK:Spectacle:G\n");
    const CardScript parsed = CardScript::parse(script);
    ASSERT_EQ(parsed.faces.size(), 1);
    const QMap<QString, QString> &svars = parsed.faces.first().svars;
    EXPECT_FALSE(svars.isEmpty());
    for (auto it = svars.constBegin(); it != svars.constEnd(); ++it) {
        EXPECT_TRUE(it.key().startsWith(QLatin1String("__kw_"))) << it.key().toStdString();
    }
}
