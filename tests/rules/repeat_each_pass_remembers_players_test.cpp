/** @file repeat_each_pass_remembers_players_test.cpp
 *  @brief t8-978: a noted-player pass that remembers the caster (`Bookkeeping | RememberObjects$ You`) plans only
 *         for the noted splice and only for the Token owner / Draw target reads; other forms stay refused.
 *  @ingroup Tests
 */

#include <QFile>
#include <QMap>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/repeat_each.h>
#include <libcockatrice/rules/script_support.h>

namespace
{

rules::RepeatEachPlan planFor(const QString &head, const QString &note, const QString &body)
{
    const QMap<QString, QString> svars{{"DBNote", note}, {"DBBody", body}};
    return rules::RepeatEachPlan::parse(rules::ScriptAbility::parse(head), svars);
}

const QString kNote = QStringLiteral("DB$ Bookkeeping | RememberObjects$ You | SubAbility$ DBBody");
const QString kNotedHead = QStringLiteral("DB$ RepeatEach | RepeatPlayers$ Player.NotedForMoney | RepeatSubAbility$ "
                                          "DBNote | ClearRememberedBeforeLoop$ True");
const QString kPlainHead = QStringLiteral(
    "SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBNote | ClearRememberedBeforeLoop$ True");

} // namespace

TEST(RepeatEachPassRemembersPlayers, MasterOfCeremoniesChainPlans)
{
    EXPECT_TRUE(
        planFor(kNotedHead, kNote, "DB$ Token | TokenOwner$ Remembered | TokenScript$ c_a_treasure_sac").isSupported());
    EXPECT_TRUE(planFor(kNotedHead, kNote, "DB$ Draw | Defined$ Remembered").isSupported());
}

TEST(RepeatEachPassRemembersPlayers, OtherRememberedPlayerReadsStayRefused)
{
    EXPECT_FALSE(planFor(kNotedHead, kNote, "DB$ LoseLife | Defined$ Remembered | LifeAmount$ 1").isSupported());
    EXPECT_FALSE(planFor(kNotedHead, kNote, "DB$ GainLife | Defined$ Remembered | LifeAmount$ 1").isSupported());
}

TEST(RepeatEachPassRemembersPlayers, ChooserAndPickerKeysReadingRememberedStayRefused)
{
    // The CHOICES-PLAYER and ChooseCard branches accept `Remembered` for a pass that names one player; here it names
    // the pass player and the caster, so each stays refused.
    EXPECT_FALSE(planFor(kNotedHead, kNote, "DB$ ChoosePlayer | Choices$ Player.OpponentOf Remembered").isSupported());
    EXPECT_FALSE(planFor(kNotedHead, kNote, "DB$ ChoosePlayer | Choices$ Player.IsRemembered").isSupported());
    EXPECT_FALSE(planFor(kNotedHead, kNote, "DB$ ChooseCard | ControlledByPlayer$ Remembered | Choices$ Creature")
                     .isSupported());
    EXPECT_FALSE(
        planFor(kNotedHead, kNote, "DB$ ChooseCard | ControlledByPlayer$ Chooser | Defined$ Remembered").isSupported());
    EXPECT_FALSE(planFor(kNotedHead, kNote, "DB$ ChooseCard | Choices$ Creature.RememberedPlayerCtrl").isSupported());
    EXPECT_FALSE(planFor(kNotedHead, kNote,
                         "DB$ ChooseCard | Choices$ Creature.RememberedPlayerOwn | "
                         "ChoiceZone$ Battlefield")
                     .isSupported());
}

TEST(RepeatEachPassRemembersPlayers, AConditionDefinedRememberedGateStaysRefused)
{
    EXPECT_FALSE(planFor(kNotedHead, kNote,
                         "DB$ Draw | Defined$ Remembered | ConditionDefined$ Remembered | "
                         "ConditionPresent$ Card | ConditionCompare$ GE1")
                     .isSupported());
}

TEST(RepeatEachPassRemembersPlayers, AConditionDefinedGateAloneStaysRefusedByTheGenericRule)
{
    // Nothing else in the link reads Remembered, so the generic refusal is the only thing that stops it.
    EXPECT_FALSE(planFor(kNotedHead, kNote,
                         "DB$ Draw | Defined$ You | ConditionDefined$ Remembered | "
                         "ConditionPresent$ Card | ConditionCompare$ GE1")
                     .isSupported());
}

TEST(RepeatEachPassRemembersPlayers, ANonNotedPassThatRemembersTheCasterStaysRefused)
{
    EXPECT_FALSE(
        planFor(kPlainHead, kNote, "DB$ Token | TokenOwner$ Remembered | TokenScript$ c_a_treasure_sac").isSupported());
    EXPECT_FALSE(planFor(kPlainHead, kNote, "DB$ Draw | Defined$ Remembered").isSupported());
}

TEST(RepeatEachPassRemembersPlayers, AnSVarAmountReadingRememberedStaysRefused)
{
    const QMap<QString, QString> svars{{"DBNote", kNote},
                                       {"DBBody", "DB$ Draw | Defined$ Remembered | NumCards$ X"},
                                       {"X", "Count$Valid Creature.RememberedPlayerCtrl"}};
    EXPECT_FALSE(rules::RepeatEachPlan::parse(rules::ScriptAbility::parse(kNotedHead), svars).isSupported());
}

TEST(RepeatEachPassRemembersPlayers, ABranchConditionSVarReadingRememberedStaysRefused)
{
    // The Branch's condition SVar is evaluated with the pass frame in place, so a Remembered word in it reads the
    // pass player plus the caster: the same refusal as every other read.
    const QMap<QString, QString> svars{{"DBNote", kNote},
                                       {"DBBody",
                                        "DB$ Branch | BranchConditionSVar$ Cond | BranchConditionSVarCompare$ GE1 | "
                                        "TrueSubAbility$ DBDraw"},
                                       {"DBDraw", "DB$ Draw | Defined$ Remembered"},
                                       {"Cond", "Count$Valid Creature.RememberedPlayerCtrl"}};
    EXPECT_FALSE(rules::RepeatEachPlan::parse(rules::ScriptAbility::parse(kNotedHead), svars).isSupported());
}

TEST(RepeatEachPassRemembersPlayers, AnExecuteOrSubAbilityKeyWhoseSVarReadsRememberedStaysRefused)
{
    for (const QString &line :
         {QStringLiteral("DB$ ImmediateTrigger | Execute$ Line"), QStringLiteral("DB$ FlipACoin | WinSubAbility$ Line"),
          QStringLiteral("DB$ Effect | StaticAbilities$ Line")}) {
        const QMap<QString, QString> svars{
            {"DBNote", kNote}, {"DBBody", line}, {"Line", "DB$ Draw | Defined$ Remembered"}};
        EXPECT_FALSE(rules::RepeatEachPlan::parse(rules::ScriptAbility::parse(kNotedHead), svars).isSupported())
            << line.toStdString();
    }
}

// The chain a named line carries on (its own SubAbility, or a line it names in turn) is read too: a nested Remembered
// read does not escape the check.
TEST(RepeatEachPassRemembersPlayers, ANestedChainUnderAnExecuteOrStaticOrBranchLineReadingRememberedStaysRefused)
{
    for (const QString &line :
         {QStringLiteral("DB$ ImmediateTrigger | Execute$ Line"), QStringLiteral("DB$ Effect | StaticAbilities$ Line"),
          QStringLiteral("DB$ Branch | BranchConditionSVar$ Cond | TrueSubAbility$ Line")}) {
        const QMap<QString, QString> svars{{"DBNote", kNote},
                                           {"DBBody", line},
                                           {"Cond", "Count$Valid Creature.YouCtrl"},
                                           {"Line", "DB$ Draw | Defined$ You | SubAbility$ DBA"},
                                           {"DBA", "DB$ Draw | Defined$ Remembered"}};
        EXPECT_FALSE(rules::RepeatEachPlan::parse(rules::ScriptAbility::parse(kNotedHead), svars).isSupported())
            << line.toStdString();
    }
}

// A caster-remembering Bookkeeping nested under an Execute, StaticAbilities or Branch line (directly or down its own
// SubAbility chain) is not a link of the pass's chain, so the pass is refused whatever the top-level Token / Draw read.
TEST(RepeatEachPassRemembersPlayers, ARememberObjectsYouNestedUnderAnotherLineIsRefused)
{
    for (const QString &line :
         {QStringLiteral("DB$ ImmediateTrigger | Execute$ Line"), QStringLiteral("DB$ Effect | StaticAbilities$ Line"),
          QStringLiteral("DB$ Branch | BranchConditionSVar$ Cond | TrueSubAbility$ Line")}) {
        for (const QString &nested : {QStringLiteral("DB$ Bookkeeping | RememberObjects$ You"),
                                      QStringLiteral("DB$ Draw | Defined$ You | SubAbility$ DBA")}) {
            const QMap<QString, QString> svars{
                {"DBNote", QStringLiteral("DB$ Draw | Defined$ You | SubAbility$ DBBody")},
                {"DBBody", line + QStringLiteral(" | SubAbility$ DBTok")},
                {"DBTok", "DB$ Token | TokenOwner$ Remembered | TokenScript$ c_a_treasure_sac"},
                {"Cond", "Count$Valid Creature.YouCtrl"},
                {"Line", nested},
                {"DBA", "DB$ Bookkeeping | RememberObjects$ You"}};
            const auto plan = rules::RepeatEachPlan::parse(rules::ScriptAbility::parse(kNotedHead), svars);
            EXPECT_FALSE(plan.isSupported()) << line.toStdString() << " / " << nested.toStdString();
        }
    }
}

// Runs the same checkSupport the coverage generator (forge_coverage_test.cpp) uses on the real script: Master of
// Ceremonies has no unsupported ability, so it is not a sole-blocker row. Skipped without FORGE_CARDSFOLDER.
TEST(RepeatEachPassRemembersPlayers, RealMasterOfCeremoniesScriptHasNoUnsupportedAbility)
{
    const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
    if (folder.isEmpty()) {
        GTEST_SKIP() << "set FORGE_CARDSFOLDER to a Forge cardsfolder";
    }
    QFile file(folder + QStringLiteral("/m/master_of_ceremonies.txt"));
    ASSERT_TRUE(file.open(QIODevice::ReadOnly));
    const auto script = rules::CardScript::parse(QString::fromUtf8(file.readAll()));
    ASSERT_FALSE(script.faces.isEmpty());
    for (const rules::CardFace &face : script.faces) {
        const rules::FaceSupport support = rules::checkSupport(face);
        EXPECT_FALSE(support.abilities.isEmpty());
        for (const rules::AbilitySupport &ab : support.abilities) {
            EXPECT_TRUE(ab.supported) << ab.source.toStdString() << ' ' << ab.reasons.join(',').toStdString();
        }
    }
}
