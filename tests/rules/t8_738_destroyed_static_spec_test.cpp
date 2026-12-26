// T8-738 S4: a `Mode$ Destroyed | Static$ True` line (Cobra Trap) with ValidCauser$. Scripts are copies of the real
// card.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_spec.h>

using namespace rules;

namespace
{
const char *kCobraTrap =
    "Name:Cobra Trap\nManaCost:4 G G\nTypes:Instant Trap\n"
    "T:Mode$ Destroyed | ValidCauser$ Player.Opponent | ValidCard$ Permanent.nonCreature+YouCtrl | "
    "Execute$ TrackValidDestroy | Static$ True\n"
    "SVar:TrackValidDestroy:DB$ Pump | RememberObjects$ TriggeredCard\n"
    "T:Mode$ TurnBegin | Execute$ TrigReset | Static$ True\n"
    "SVar:TrigReset:DB$ Cleanup | ClearRemembered$ True\n"
    "SVar:SetTrap:Remembered$Amount\n"
    "S:Mode$ AlternativeCost | ValidSA$ Spell.Self | EffectZone$ All | Cost$ G | CheckSVar$ SetTrap\n"
    "A:SP$ Token | TokenAmount$ 4 | TokenScript$ g_1_1_snake | TokenOwner$ You\n";

QString destroyedReasons(const QString &line)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Bear\nPT:1/1\n") + line +
                         QStringLiteral("\nSVar:X:DB$ Pump | RememberObjects$ TriggeredCard\n");
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    QStringList all;
    for (const auto &t : s.abilities) {
        if (t.source.startsWith(QLatin1Char('T'))) {
            all += t.reasons;
        }
    }
    return all.join(QLatin1Char(','));
}
} // namespace

TEST(T8738DestroyedStatic, ValidCauserIsParsedNotAReason)
{
    const TriggerSpec spec = TriggerSpec::parse(ScriptAbility::parse(
        QStringLiteral("Mode$ Destroyed | ValidCauser$ Player.Opponent | ValidCard$ Permanent.nonCreature+YouCtrl | "
                       "Execute$ X | Static$ True")));
    EXPECT_FALSE(spec.unsupported.contains(QStringLiteral("trigger-param:Destroyed.ValidCauser")));
    EXPECT_TRUE(spec.staticRuns);
}

TEST(T8738DestroyedStatic, CobraTrapKeepsOnlyItsPumpRememberLinkManual)
{
    // ValidCauser$ is read; what is left is the chain's `DB$ Pump | RememberObjects$ TriggeredCard`, which no resolver
    // reads (a Pump that only remembers), so the trigger keeps that one reason.
    const FaceSupport s = checkSupport(CardScript::parse(QString::fromLatin1(kCobraTrap)).faces[0]);
    for (const auto &t : s.abilities) {
        for (const QString &r : t.reasons) {
            EXPECT_FALSE(r.contains(QStringLiteral("ValidCauser"))) << "reason";
        }
    }
}

TEST(T8738DestroyedStatic, ABookkeepingChainOnTheStaticLineRuns)
{
    EXPECT_EQ(destroyedReasons(QStringLiteral("T:Mode$ Destroyed | ValidCauser$ Player.Opponent | ValidCard$ "
                                              "Permanent.nonCreature+YouCtrl | Execute$ B | Static$ True\n"
                                              "SVar:B:DB$ Bookkeeping | RememberObjects$ TriggeredCard")),
              QString());
}

TEST(T8738DestroyedStatic, AnUnreadCauserShapeStaysManual)
{
    EXPECT_NE(destroyedReasons(QStringLiteral(
                  "T:Mode$ Destroyed | ValidCauser$ Foo.Bar | ValidCard$ Card | Execute$ X | Static$ True")),
              QString());
}
