// One owner per effect API (#4656, #4719): EffectRegistry holds the one entry for each API the engine supports, a
// family's check or the parameters the generic readers understand. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList linkReasons(const QString &text)
{
    return checkAbilityLink(ScriptAbility::parse(text), false, nullptr);
}

bool refusesParam(const QStringList &reasons, const QString &api)
{
    return reasons.contains(QStringLiteral("param:%1.Bogus").arg(api));
}
} // namespace

TEST(EffectRegistryOwner, ASecondBuiltInEntryIsFatal)
{
    EffectRegistry &registry = EffectRegistry::instance();
    ASSERT_NE(registry.entry(QStringLiteral("Draw")), nullptr);
    EXPECT_DEATH(registry.addOwner(QStringLiteral("Draw"), EffectCheck{}), "");
}

TEST(EffectRegistryOwner, EveryEntryOwnsItsLinks)
{
    const EffectRegistry &registry = EffectRegistry::instance();
    QStringList apis = registry.allApis();
    EXPECT_EQ(apis.removeDuplicates(), 0);
    for (const QString &api : apis) {
        const EffectCheck *entry = registry.entry(api);
        EXPECT_TRUE(entry->check || entry->linkParams) << api.toStdString();
        // A family that covers only some links says what judges the others.
        EXPECT_TRUE(!entry->coversLink || entry->linkParams) << api.toStdString();
    }
}

TEST(EffectRegistryOwner, AnApiWithNoEntryIsUnsupported)
{
    EXPECT_EQ(EffectRegistry::instance().entry(QStringLiteral("Frobnicate")), nullptr);
    EXPECT_TRUE(linkReasons(QStringLiteral("DB$ Frobnicate")).contains(QStringLiteral("api:Frobnicate")));
}

TEST(EffectRegistryOwner, ParameterOnlyEntriesRefuseUnknownParameters)
{
    EXPECT_EQ(EffectRegistry::instance().find(QStringLiteral("Draw")), nullptr);
    EXPECT_TRUE(linkReasons(QStringLiteral("DB$ Draw | NumCards$ 2")).isEmpty());
    EXPECT_TRUE(refusesParam(linkReasons(QStringLiteral("DB$ Draw | Bogus$ 1")), QStringLiteral("Draw")));
}

TEST(EffectRegistryOwner, SplitApisStillRefuse)
{
    // Each pair: a link the generic readers judge, then one the family covers.
    const QList<std::pair<QString, QString>> links = {
        {QStringLiteral("ChangeZone"), QStringLiteral("DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile")},
        {QStringLiteral("PutCounter"), QStringLiteral("DB$ PutCounter | CounterType$ P1P1")},
        {QStringLiteral("PutCounter"),
         QStringLiteral("DB$ PutCounter | CounterType$ P1P1 | Optional$ True | UpTo$ True")},
        {QStringLiteral("RemoveCounter"), QStringLiteral("DB$ RemoveCounter | CounterType$ P1P1")},
        {QStringLiteral("RemoveCounter"), QStringLiteral("DB$ RemoveCounter | CounterType$ Any")},
        {QStringLiteral("Pump"), QStringLiteral("DB$ Pump | NumAtt$ 1")},
        {QStringLiteral("Pump"), QStringLiteral("DB$ Pump | PumpZone$ Graveyard | KW$ Flashback")},
        {QStringLiteral("PumpAll"), QStringLiteral("DB$ PumpAll | NumAtt$ 1")},
        {QStringLiteral("Discard"), QStringLiteral("DB$ Discard | Mode$ TgtChoose")},
        {QStringLiteral("Discard"), QStringLiteral("DB$ Discard | Mode$ TgtChoose | AnyNumber$ True")},
    };
    for (const auto &[api, link] : links) {
        EXPECT_TRUE(refusesParam(linkReasons(link + QStringLiteral(" | Bogus$ 1")), api))
            << link.toStdString() << ": " << linkReasons(link).join(' ').toStdString();
    }
}
