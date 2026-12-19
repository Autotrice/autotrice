// t5a-repeateach-remember-keys: an inner link's Remember*/Forget* key is planned instead of refused.
// Each iteration runs the chain against the same remembered set, so a read inside the iteration is planned only when
// a Cleanup frames it; a write alone feeds the links after the RepeatEach, as Forge's shared memory does.
// Scripts are made-up cards.

#include <QMap>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/repeat_each.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{

RepeatEachPlan planFor(const QString &sub, const QMap<QString, QString> &extra = {})
{
    QMap<QString, QString> svars{{"DBA", sub}};
    for (auto it = extra.cbegin(); it != extra.cend(); ++it) {
        svars.insert(it.key(), it.value());
    }
    return RepeatEachPlan::parse(ScriptAbility::parse("SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBA"),
                                 svars);
}

RepeatEachPlan planForCard(const QString &sub, const QMap<QString, QString> &extra = {})
{
    QMap<QString, QString> svars{{"DBA", sub}};
    for (auto it = extra.cbegin(); it != extra.cend(); ++it) {
        svars.insert(it.key(), it.value());
    }
    return RepeatEachPlan::parse(ScriptAbility::parse("SP$ RepeatEach | RepeatCards$ Creature | RepeatSubAbility$ DBA"),
                                 svars);
}

bool reasonContains(const QStringList &reasons, const QString &part)
{
    for (const QString &reason : reasons) {
        if (reason.contains(part)) {
            return true;
        }
    }
    return false;
}

FaceSupport supportOf(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") +
                         QString::fromLatin1(ability) + QLatin1Char('\n') + QString::fromLatin1(extra);
    return checkSupport(CardScript::parse(text).faces[0]);
}

bool supported(const char *ability, const char *extra = "")
{
    const FaceSupport s = supportOf(ability, extra);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}

} // namespace

TEST(T5RepeateachRememberKeys, RememberOnlyInnerLinkIsPlanned)
{
    const auto plan =
        planFor("DB$ Discard | Defined$ Player.IsRemembered | Mode$ Hand | RememberDiscarded$ True");
    EXPECT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
}

TEST(T5RepeateachRememberKeys, TokenRememberTokensIsPlanned)
{
    const auto plan = planFor("DB$ Token | TokenScript$ g_1_1_goblin | TokenOwner$ Player.IsRemembered | "
                              "RememberTokens$ True");
    EXPECT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
}

TEST(T5RepeateachRememberKeys, BookkeepingRememberAllIsPlanned)
{
    const auto plan = planFor("DB$ Bookkeeping | RememberAll$ Creature.ChosenType");
    EXPECT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
}

TEST(T5RepeateachRememberKeys, ChangeZoneRememberAndForgetArePlanned)
{
    const QString move = QStringLiteral("DB$ ChangeZone | Origin$ Graveyard | Destination$ Exile | "
                                        "ChangeType$ Card | ChangeNum$ 1 | Mandatory$ True");
    const auto remembers = planFor(move + " | RememberChanged$ True");
    EXPECT_TRUE(remembers.isSupported()) << remembers.reasons.join(",").toStdString();
    const auto forgets = planFor(move + " | ForgetChanged$ True");
    EXPECT_TRUE(forgets.isSupported()) << forgets.reasons.join(",").toStdString();
}

TEST(T5RepeateachRememberKeys, CardIterationRememberKeysArePlanned)
{
    const auto plan = planForCard("DB$ Token | TokenScript$ g_1_1_goblin | RememberTokens$ True");
    EXPECT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
}

TEST(T5RepeateachRememberKeys, RememberedAmountReadInsideAFramedIterationIsSupported)
{
    // The Cleanup after the read empties the set, so the next iteration reads only its own discards.
    const auto plan = planFor("DB$ Discard | Defined$ Player.IsRemembered | Mode$ Hand | RememberDiscarded$ True | "
                              "SubAbility$ DBDraw",
                              {{"DBDraw", "DB$ Draw | Defined$ Player.IsRemembered | NumCards$ X | SubAbility$ DBClean"},
                               {"DBClean", "DB$ Cleanup | ClearRemembered$ True"},
                               {"X", "Remembered$Amount"}});
    EXPECT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
}

TEST(T5RepeateachRememberKeys, RememberedAmountReadWithoutACleanupStaysManual)
{
    // Without the Cleanup, the second iteration would count the first iteration's discards too.
    const auto plan = planFor("DB$ Discard | Defined$ Player.IsRemembered | Mode$ Hand | RememberDiscarded$ True | "
                              "SubAbility$ DBDraw",
                              {{"DBDraw", "DB$ Draw | Defined$ Player.IsRemembered | NumCards$ X"},
                               {"X", "Remembered$Amount"}});
    EXPECT_FALSE(plan.isSupported());
    EXPECT_TRUE(reasonContains(plan.reasons, QStringLiteral("repeat:Remembered.no-cleanup")))
        << plan.reasons.join(",").toStdString();
}

TEST(T5RepeateachRememberKeys, RememberedAmountReadBeforeItsProducerStaysManual)
{
    const auto plan = planFor("DB$ Draw | Defined$ Player.IsRemembered | NumCards$ X | SubAbility$ DBDiscard",
                              {{"DBDiscard", "DB$ Discard | Defined$ Player.IsRemembered | Mode$ Hand | "
                                             "RememberDiscarded$ True | SubAbility$ DBClean"},
                               {"DBClean", "DB$ Cleanup | ClearRemembered$ True"},
                               {"X", "Remembered$Amount"}});
    EXPECT_FALSE(plan.isSupported());
    EXPECT_TRUE(reasonContains(plan.reasons, QStringLiteral("repeat:Remembered.no-producer")))
        << plan.reasons.join(",").toStdString();
}

TEST(T5RepeateachRememberKeys, ReadingTheRememberedSetInsideACardIterationStaysManual)
{
    // The iteration card stands in for RememberedController, but Defined$ Remembered would mean the whole shared
    // set: the parser keeps that manual until the iteration can frame it.
    const auto plan = planForCard("DB$ Token | TokenScript$ g_1_1_goblin | RememberTokens$ True | "
                                  "SubAbility$ DBPump",
                                  {{"DBPump", "DB$ Pump | Defined$ Remembered"}});
    EXPECT_FALSE(plan.isSupported());
}

TEST(T5RepeateachRememberKeys, FullScriptRemembersAcrossIterations)
{
    // Each iteration discards and remembers; the tail no longer needs the set, so the Cleanup ends it.
    const FaceSupport s = supportOf("RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBDiscard | "
                                    "SubAbility$ DBClean",
                                    "SVar:DBDiscard:DB$ Discard | Defined$ Player.IsRemembered | Mode$ Hand | "
                                    "RememberDiscarded$ True\n"
                                    "SVar:DBClean:DB$ Cleanup | ClearRemembered$ True\n");
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_TRUE(s.abilities[0].supported) << s.abilities[0].reasons.join(",").toStdString();
}

TEST(T5RepeateachRememberKeys, FullScriptWithoutACleanupAfterTheReadStaysManual)
{
    EXPECT_FALSE(supported("RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBDiscard | SubAbility$ DBDraw",
                           "SVar:DBDiscard:DB$ Discard | Defined$ Player.IsRemembered | Mode$ Hand | "
                           "RememberDiscarded$ True\n"
                           "SVar:DBDraw:DB$ Draw | Defined$ Player.IsRemembered | NumCards$ X\n"
                           "SVar:X:Remembered$Amount\n"));
}
