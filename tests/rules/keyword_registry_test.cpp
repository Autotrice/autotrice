// The KeywordRegistry owns the keyword families: their status, expansion and diagnosis.
#include <algorithm>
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

// Ability indices depend on the expansion pass order, so the order is behaviour.
TEST(KeywordRegistry, PassOrderMatchesOldChain)
{
    QStringList names;
    for (const KeywordPass &pass : KeywordRegistry::instance().passes()) {
        names << QString::fromLatin1(pass.name);
    }
    const QString expected = QStringLiteral(
        "Evoke StoredChosenAmount Spectacle Emerge Mutate BeginPhaseOptional Blitz Dash Impending Bestow Warp "
        "Prototype Overload Awaken PseudoKicker AnnouncedCost HandExileDiscount Evolve LivingWeapon LivingMetal "
        "Exploit Soulbond Fabricate Champion HandSelfCost Specialize Scavenge GraveTokenCopy Encore Ninjutsu "
        "CumulativeUpkeep CumulativeUpkeepGrant Echo VanishingFading PersistUndying Afterlife SplitSecond Soulshift "
        "Recover Storm Replicate Casualty Conspire Demonstrate SquadOffspring Reflect Gravestorm Class Prowess "
        "CombatSentence CounterEntry Riot Unleash Tribute Exalted Ingest Extort Increment Bushido Rampage Hideaway "
        "Haunt Cipher Epic Flanking Provoke PartnerWith Mobilize Firebending RollAdjust AttackTriggers DoubleTeam "
        "Myriad Enlist Cascade Ripple StackCascadeStatics Rebound Paradigm Amplify Suspend DelayedAbilityLine "
        "NameCardLine CopyAddedTrigger");
    EXPECT_EQ(names, expected.split(QLatin1Char(' ')));
}

// Guards the single unified registry against orphan callbacks, duplicate bindings, and silent unlisted drift.
TEST(KeywordRegistry, SingleSourceParity)
{
    const KeywordRegistry &registry = KeywordRegistry::instance();
    const auto &entries = registry.entries();
    const auto &passes = registry.passes();
    const auto &checks = registry.checks();

    qsizetype listed = 0;
    qsizetype unlisted = 0;
    for (const KeywordEntry &entry : entries) {
        if (entry.listed) {
            ++listed;
        } else {
            ++unlisted;
            EXPECT_TRUE(!entry.expanders.isEmpty() || !entry.diagnosers.isEmpty())
                << entry.automation.family.toStdString();
        }
        for (qsizetype i = 0; i < entry.expanders.size(); ++i) {
            EXPECT_EQ(entry.expanders.indexOf(entry.expanders[i]), i) << entry.automation.family.toStdString();
            const auto it = std::find_if(passes.cbegin(), passes.cend(),
                                         [&](const KeywordPass &p) { return p.expand == entry.expanders[i]; });
            ASSERT_NE(it, passes.cend()) << "unregistered expander on " << entry.automation.family.toStdString();
            EXPECT_TRUE(it->families.contains(entry.automation.family))
                << it->name << " missing " << entry.automation.family.toStdString();
        }
        for (qsizetype i = 0; i < entry.diagnosers.size(); ++i) {
            EXPECT_EQ(entry.diagnosers.indexOf(entry.diagnosers[i]), i) << entry.automation.family.toStdString();
            const auto it = std::find_if(checks.cbegin(), checks.cend(),
                                         [&](const KeywordCheck &c) { return c.diagnose == entry.diagnosers[i]; });
            ASSERT_NE(it, checks.cend()) << "unregistered diagnoser on " << entry.automation.family.toStdString();
            EXPECT_TRUE(it->families.contains(entry.automation.family))
                << it->name << " missing " << entry.automation.family.toStdString();
        }
    }

    qsizetype shapePasses = 0;
    for (qsizetype i = 0; i < passes.size(); ++i) {
        const KeywordPass &pass = passes[i];
        ASSERT_NE(pass.expand, nullptr) << pass.name;
        for (qsizetype j = i + 1; j < passes.size(); ++j) {
            EXPECT_NE(pass.expand, passes[j].expand) << pass.name << " duplicates " << passes[j].name;
        }
        EXPECT_EQ(pass.shapeOnly, pass.families.isEmpty()) << pass.name;
        if (pass.shapeOnly) {
            ++shapePasses;
        }
        for (qsizetype k = 0; k < pass.families.size(); ++k) {
            const QString &fam = pass.families[k];
            EXPECT_EQ(pass.families.indexOf(fam), k) << pass.name << ": duplicate " << fam.toStdString();
            const KeywordEntry *entry = registry.find(fam);
            ASSERT_NE(entry, nullptr) << pass.name << ": " << fam.toStdString();
            EXPECT_TRUE(entry->expanders.contains(pass.expand)) << pass.name << ": " << fam.toStdString();
        }
    }

    qsizetype shapeChecks = 0;
    for (qsizetype i = 0; i < checks.size(); ++i) {
        const KeywordCheck &check = checks[i];
        ASSERT_NE(check.diagnose, nullptr) << check.name;
        for (qsizetype j = i + 1; j < checks.size(); ++j) {
            EXPECT_NE(check.diagnose, checks[j].diagnose) << check.name << " duplicates " << checks[j].name;
        }
        EXPECT_EQ(check.shapeOnly, check.families.isEmpty()) << check.name;
        if (check.shapeOnly) {
            ++shapeChecks;
        }
        for (qsizetype k = 0; k < check.families.size(); ++k) {
            const QString &fam = check.families[k];
            EXPECT_EQ(check.families.indexOf(fam), k) << check.name << ": duplicate " << fam.toStdString();
            const KeywordEntry *entry = registry.find(fam);
            ASSERT_NE(entry, nullptr) << check.name << ": " << fam.toStdString();
            EXPECT_TRUE(entry->diagnosers.contains(check.diagnose)) << check.name << ": " << fam.toStdString();
        }
    }

    // Exact baseline counts (208 listed + 30 unlisted; 76 family + 8 shape passes; 93 family + 7 shape checks).
    EXPECT_EQ(entries.size(), 238);
    EXPECT_EQ(listed, 208);
    EXPECT_EQ(unlisted, 30);
    EXPECT_EQ(passes.size(), 84);
    EXPECT_EQ(shapePasses, 8);
    EXPECT_EQ(checks.size(), 100);
    EXPECT_EQ(shapeChecks, 7);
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
