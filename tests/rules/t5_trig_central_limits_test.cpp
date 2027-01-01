// T5B-TRIG-CENTRAL-LIMITS: the per-trigger limits and markers every mode shares, read once in
// TriggerSpec::parseZonesAndResolve: ResolvingCheck$ (judge a gate expression again as the trigger resolves),
// Mandatory$ True, ForReveal$ True, Stackable$ and ActivationLimit$ with its reminder text. Scripts are made-up
// cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_mode.h>
#include <libcockatrice/rules/trigger_spec.h>

using namespace rules;

namespace
{

TriggerSpec specOf(const QString &params)
{
    return TriggerSpec::parse(ScriptAbility::parse(params));
}

/// The first ability's support for a made-up card whose T: line is @p trigger and whose Execute$ Trig runs @p link.
AbilitySupport supportOf(const QString &trigger, const QString &link = QStringLiteral("DB$ Draw | NumCards$ 1"))
{
    CardFace face;
    face.triggers.append(ScriptAbility::parse(trigger));
    face.svars.insert(QStringLiteral("Trig"), link);
    const FaceSupport support = checkSupport(face);
    return support.abilities.isEmpty() ? AbilitySupport{} : support.abilities[0];
}

QString reasonsOf(const QString &trigger, const QString &link = QStringLiteral("DB$ Draw | NumCards$ 1"))
{
    return supportOf(trigger, link).reasons.join(QLatin1Char(','));
}

} // namespace

TEST(TrigCentralLimits, ResolvingCheckNamesTheGateToJudgeAgain)
{
    // A state trigger's gate is judged when it is offered only, unless ResolvingCheck$ names it.
    EXPECT_TRUE(specOf("Mode$ Always | IsPresent$ Card.Self | Execute$ X").noResolvingCheck);
    const TriggerSpec first =
        specOf("Mode$ Always | IsPresent$ Card.Self+Enchantment | ResolvingCheck$ IsPresent | Execute$ X");
    EXPECT_FALSE(first.noResolvingCheck);
    EXPECT_TRUE(first.unsupported.isEmpty()) << first.unsupported.join(QLatin1Char(',')).toStdString();
    EXPECT_EQ(first.resolvingCheckKey, QStringLiteral("IsPresent"));
    EXPECT_TRUE(first.resolvingGate.hasPresence);
    EXPECT_FALSE(first.resolvingGate.secondPresence);
    // The second gate expression is named the same way, and only it is kept for the resolver: its own compare,
    // not the first expression's.
    const TriggerSpec second = specOf("Mode$ Always | IsPresent$ Card.Self | IsPresent2$ Creature.OppCtrl | "
                                      "PresentCompare2$ GE7 | ResolvingCheck$ IsPresent2 | Execute$ X");
    EXPECT_FALSE(second.noResolvingCheck);
    EXPECT_TRUE(second.unsupported.isEmpty()) << second.unsupported.join(QLatin1Char(',')).toStdString();
    EXPECT_EQ(second.resolvingCheckKey, QStringLiteral("IsPresent2"));
    EXPECT_TRUE(second.resolvingGate.hasPresence);
    EXPECT_EQ(second.resolvingGate.presentCompare.value, 7) << "only the named expression is judged again";
    // The plain words name no expression: True checks the whole gate again, False does not.
    EXPECT_TRUE(
        specOf("Mode$ Always | IsPresent$ Card.Self | ResolvingCheck$ True | Execute$ X").resolvingCheckKey.isEmpty());
    EXPECT_FALSE(specOf("Mode$ Always | IsPresent$ Card.Self | ResolvingCheck$ True | Execute$ X").noResolvingCheck);
    EXPECT_TRUE(
        specOf("Mode$ Always | IsPresent$ Card.Self | ResolvingCheck$ False | Execute$ X").resolvingCheckKey.isEmpty());
    EXPECT_TRUE(specOf("Mode$ Always | IsPresent$ Card.Self | ResolvingCheck$ False | Execute$ X").noResolvingCheck);
}

TEST(TrigCentralLimits, ResolvingCheckKeepsWordsTheGateDoesNotHold)
{
    // IsPresent2 is named but the trigger has no second expression: the server cannot judge it again.
    const TriggerSpec absent = specOf("Mode$ Always | IsPresent$ Card.Self | ResolvingCheck$ IsPresent2 | Execute$ X");
    EXPECT_TRUE(absent.unsupported.contains(QStringLiteral("trigger-param:Always.ResolvingCheck")));
    const TriggerSpec unknown = specOf("Mode$ Always | IsPresent$ Card.Self | ResolvingCheck$ Bogus | Execute$ X");
    EXPECT_TRUE(unknown.unsupported.contains(QStringLiteral("trigger-param:Always.ResolvingCheck")));
    EXPECT_TRUE(reasonsOf("Mode$ Always | IsPresent$ Card.Self | ResolvingCheck$ IsPresent | Execute$ Trig").isEmpty());
}

TEST(TrigCentralLimits, MandatoryTrueIsTheOfferEveryTriggerAlreadyMakes)
{
    EXPECT_TRUE(reasonsOf("Mode$ Attacks | ValidCard$ Card.Self | Mandatory$ True | Execute$ Trig").isEmpty());
    // Anything but True is not read: the trigger stays manual.
    EXPECT_TRUE(reasonsOf("Mode$ Attacks | ValidCard$ Card.Self | Mandatory$ False | Execute$ Trig")
                    .contains(QStringLiteral("trigger-param:Attacks.Mandatory")));
}

TEST(TrigCentralLimits, ForRevealMarksTheDrawTriggerWhoseChainReveals)
{
    EXPECT_TRUE(
        reasonsOf("Mode$ Drawn | ValidCard$ Card.YouOwn | Number$ 1 | ForReveal$ True | Execute$ Trig").isEmpty());
    EXPECT_TRUE(reasonsOf("Mode$ Drawn | ValidCard$ Card.YouOwn | Number$ 1 | ForReveal$ False | Execute$ Trig")
                    .contains(QStringLiteral("trigger-param:Drawn.ForReveal")));
}

TEST(TrigCentralLimits, StackableIsTheEffectsKey)
{
    EXPECT_TRUE(reasonsOf("Mode$ SpellCast | ValidCard$ Card | Stackable$ False | Execute$ Trig").isEmpty());
    EXPECT_TRUE(reasonsOf("Mode$ SpellCast | ValidCard$ Card | Stackable$ Maybe | Execute$ Trig")
                    .contains(QStringLiteral("trigger-param:SpellCast.Stackable")));
}

TEST(TrigCentralLimits, ActivationLimitReadsAReminderTextAfterTheNumber)
{
    const TriggerSpec plain = specOf("Mode$ Drawn | ValidCard$ Card.YouCtrl | ActivationLimit$ 2 | Execute$ X");
    EXPECT_EQ(plain.activationLimit, 2);
    EXPECT_TRUE(plain.unsupported.isEmpty()) << plain.unsupported.join(QLatin1Char(',')).toStdString();
    // Forge appends the reminder text after a colon: the number before it is the limit.
    const TriggerSpec reminder =
        specOf("Mode$ Drawn | ValidCard$ Card.YouCtrl | ActivationLimit$ 2:Activate only twice each turn | Execute$ X");
    EXPECT_EQ(reminder.activationLimit, 2);
    EXPECT_TRUE(reminder.unsupported.isEmpty()) << reminder.unsupported.join(QLatin1Char(',')).toStdString();
    // An expression is not a count the offers can keep.
    const TriggerSpec expression = specOf("Mode$ Drawn | ValidCard$ Card.YouCtrl | ActivationLimit$ X | Execute$ X");
    EXPECT_EQ(expression.activationLimit, 0);
    EXPECT_TRUE(expression.unsupported.contains(QStringLiteral("trigger-param:Drawn.ActivationLimit")));
}

TEST(TrigCentralLimits, EveryModeApiDropsTheCentralLimits)
{
    // A parser shared by several Mode$ values may file unknown parameters under one of their names
    // (SpellCastOrCopy is parsed as SpellCast): the central limits must still be read (#4656 follow-up).
    const QStringList keys = {"ActivationLimit", "GameActivationLimit", "ResolvedLimit",
                              "Mandatory",       "ForReveal",           "Stackable"};
    for (const TriggerMode &mode : TriggerModeRegistry::instance().modes()) {
        for (const QString &api : mode.apis) {
            const TriggerSpec spec = specOf(QStringLiteral("Mode$ %1 | ActivationLimit$ 1 | GameActivationLimit$ 1 | "
                                                           "ResolvedLimit$ 1 | Mandatory$ True | ForReveal$ True | "
                                                           "Stackable$ False | Execute$ X")
                                                .arg(api));
            for (const QString &reason : spec.unsupported) {
                EXPECT_FALSE(keys.contains(reason.section(QLatin1Char('.'), -1))) << reason.toStdString();
            }
        }
    }
}

TEST(TrigCentralLimits, SpellCastOrCopyWithACentralKeyIsSupported)
{
    const TriggerSpec spec = specOf("Mode$ SpellCastOrCopy | ValidCard$ Card | Stackable$ False | Execute$ X");
    EXPECT_EQ(spec.unsupported, QStringList());
}
