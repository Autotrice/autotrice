// One owner per effect API: EffectRegistry holds the one entry for each API the engine supports, a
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

TEST(EffectRegistryOwner, FoldedApisOwnAllLinks)
{
    const EffectRegistry &registry = EffectRegistry::instance();
    for (const char *name : {"PutCounter", "RemoveCounter", "Discard", "Pump", "PumpAll"}) {
        const QString api = QString::fromLatin1(name);
        const EffectCheck *entry = registry.entry(api);
        ASSERT_NE(entry, nullptr) << name;
        EXPECT_TRUE(entry->check) << name;
        EXPECT_FALSE(entry->linkParams.has_value()) << name;
    }

    // PutCounter: generic and extended branches.
    EXPECT_TRUE(linkReasons(QStringLiteral("DB$ PutCounter | CounterType$ P1P1 | CounterNum$ 1")).isEmpty());
    EXPECT_TRUE(linkReasons(QStringLiteral("DB$ PutCounter | CounterType$ Any | CounterNum$ 1"))
                    .contains(QStringLiteral("counter:PutCounter.type")));
    EXPECT_TRUE(linkReasons(QStringLiteral("DB$ PutCounter | Adapt$ 2")).isEmpty());
    EXPECT_TRUE(linkReasons(QStringLiteral("DB$ PutCounter | Adapt$ 2 | Monstrosity$ 2"))
                    .contains(QStringLiteral("param:PutCounter.Adapt-with-Monstrosity")));

    // RemoveCounter: generic (including RememberRemoved$ False) and extended branches.
    EXPECT_TRUE(linkReasons(QStringLiteral("DB$ RemoveCounter | CounterType$ P1P1 | CounterNum$ 1")).isEmpty());
    EXPECT_TRUE(
        linkReasons(QStringLiteral("DB$ RemoveCounter | CounterType$ P1P1 | CounterNum$ 1 | RememberRemoved$ False"))
            .contains(QStringLiteral("param:RemoveCounter.RememberRemoved")));
    EXPECT_TRUE(
        linkReasons(QStringLiteral("DB$ RemoveCounter | CounterType$ P1P1 | CounterNum$ 1 | RememberRemoved$ True"))
            .isEmpty());
    EXPECT_TRUE(linkReasons(QStringLiteral("DB$ RemoveCounter | CounterType$ Any | CounterNum$ 1")).isEmpty());
    EXPECT_TRUE(linkReasons(QStringLiteral("DB$ RemoveCounter | CounterType$ P1P1 | CounterNum$ Any | UpTo$ True"))
                    .contains(QStringLiteral("param:RemoveCounter.UpTo")));

    // Discard: generic, UnlessType$, AnyNumber$, and trigger-scoped Defined$ (without recursion).
    EXPECT_TRUE(linkReasons(QStringLiteral("DB$ Discard | Mode$ TgtChoose | NumCards$ 1")).isEmpty());
    EXPECT_TRUE(linkReasons(QStringLiteral("DB$ Discard | Mode$ Bogus | NumCards$ 1"))
                    .contains(QStringLiteral("param:Discard.Mode")));
    EXPECT_TRUE(
        linkReasons(QStringLiteral("DB$ Discard | Mode$ TgtChoose | NumCards$ 1 | UnlessType$ Card.Land")).isEmpty());
    EXPECT_TRUE(linkReasons(QStringLiteral("DB$ Discard | Mode$ TgtChoose | AnyNumber$ True")).isEmpty());
    EXPECT_TRUE(linkReasons(QStringLiteral("DB$ Discard | Mode$ Defined | NumCards$ 1 | UnlessType$ Card.Land"))
                    .contains(QStringLiteral("param:Discard.UnlessType")));
    EXPECT_TRUE(linkReasons(QStringLiteral("DB$ Discard | Mode$ TgtChoose | NumCards$ 1 | AnyNumber$ True"))
                    .contains(QStringLiteral("param:Discard.AnyNumber")));
    const ScriptAbility scopedDiscard =
        ScriptAbility::parse(QStringLiteral("DB$ Discard | Defined$ TriggeredPlayer | Mode$ TgtChoose | NumCards$ 1 | "
                                            "UnlessType$ Card.Land"));
    TriggerScope withPlayer;
    withPlayer.hasTriggeredPlayer = true;
    EXPECT_TRUE(checkAbilityLink(scopedDiscard, false, nullptr, withPlayer).isEmpty());
    EXPECT_TRUE(checkAbilityLink(scopedDiscard, false, nullptr, TriggerScope{})
                    .contains(QStringLiteral("defined:Discard.TriggeredPlayer")));

    // Pump / PumpAll: generic and Flashback-grant branches.
    EXPECT_TRUE(linkReasons(QStringLiteral("DB$ Pump | NumAtt$ 1")).isEmpty());
    EXPECT_TRUE(linkReasons(QStringLiteral("DB$ Pump | ValidTgts$ Card | TgtZone$ Graveyard | PumpZone$ Graveyard | "
                                           "KW$ Flashback"))
                    .isEmpty());
    EXPECT_TRUE(linkReasons(QStringLiteral("DB$ Pump | ValidTgts$ Card | TgtZone$ Hand | PumpZone$ Graveyard | "
                                           "KW$ Flashback"))
                    .contains(QStringLiteral("param:Pump.TgtZone")));
    EXPECT_TRUE(linkReasons(QStringLiteral("DB$ PumpAll | ValidCards$ Creature | NumAtt$ 1")).isEmpty());
    EXPECT_TRUE(
        linkReasons(QStringLiteral("DB$ PumpAll | ValidCards$ Card | PumpZone$ Graveyard | KW$ Flashback")).isEmpty());
    EXPECT_TRUE(linkReasons(QStringLiteral("DB$ PumpAll | PumpZone$ Graveyard | KW$ Flashback"))
                    .contains(QStringLiteral("param:PumpAll.ValidCards")));
}
