// DELAYED-REFS: DelayedTriggerSpec reads `RememberObjects$` naming a card of the outer trigger's event, and names a
// reason for the forms the server can't run safely. Made-up lines in Forge's script syntax.

#include <QMap>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effects/effect_static.h>

using namespace rules;

namespace
{
using Object = DelayedTriggerSpec::TriggeredObject;

DelayedTriggerSpec parse(const QString &remember, const QString &mode, const QString &execute)
{
    const QString line =
        QStringLiteral("DB$ DelayedTrigger | Mode$ %1 | Execute$ Act | RememberObjects$ %2").arg(mode, remember);
    const QMap<QString, QString> svars = {
        {"Delay", line},
        {"Act", execute},
        {"Return", "DB$ ChangeZone | Defined$ Remembered | Origin$ Graveyard | Destination$ Hand"}};
    return DelayedTriggerSpec::parse(ScriptAbility::parse(line), svars);
}
const QString kEndStep = QStringLiteral("Phase | Phase$ End of Turn");
const QString kDestroy = QStringLiteral("DB$ Destroy | Defined$ Remembered");
} // namespace

TEST(DelayedRefsSpec, TheEventsCardsAreRead)
{
    const QList<QPair<QString, Object>> forms = {{"TriggeredNewCardLKICopy", Object::NewCard},
                                                 {"TriggeredAttackerLKICopy", Object::Attacker},
                                                 {"TriggeredBlockerLKICopy", Object::Blocker},
                                                 {"TriggeredTargetLKICopy", Object::Target}};
    for (const auto &form : forms) {
        const DelayedTriggerSpec spec = parse(form.first, kEndStep, kDestroy);
        EXPECT_TRUE(spec.supported()) << form.first.toStdString() << ": " << spec.reasons.join(",").toStdString();
        EXPECT_EQ(spec.triggeredObject, form.second);
        EXPECT_EQ(spec.svar, QString("Delay"));
    }
    EXPECT_EQ(parse("Self", kEndStep, kDestroy).triggeredObject, Object::None);
}

TEST(DelayedRefsSpec, OtherEventNamesStayManual)
{
    for (const char *form : {"TriggeredCardLKICopy", "TriggeredSource", "TriggeredNewCardLKICopy & TriggeredCardOwner",
                             "TriggeredBlockersLKICopy"}) {
        EXPECT_TRUE(parse(form, kEndStep, kDestroy).reasons.contains(QString("delayed:RememberObjects.") + form))
            << form;
    }
}

TEST(DelayedRefsSpec, OnlyAPhaseTriggerCarriesThem)
{
    const DelayedTriggerSpec spec =
        parse("TriggeredAttackerLKICopy", "SpellCast | ValidActivatingPlayer$ You", kDestroy);
    EXPECT_TRUE(spec.reasons.contains("delayed:RememberObjects.TriggeredAttackerLKICopy.SpellCast"))
        << spec.reasons.join(",").toStdString();
}

TEST(DelayedRefsSpec, AnEffectThatDoesNotCheckTheObjectStaysManual)
{
    const QString pump = QStringLiteral("DB$ Pump | Defined$ Remembered | NumAtt$ 1");
    EXPECT_TRUE(
        parse("TriggeredAttackerLKICopy", kEndStep, pump).reasons.contains("delayed:RememberObjects.Execute.Pump"));
    EXPECT_FALSE(parse("Targeted", kEndStep, pump).reasons.contains("delayed:RememberObjects.Execute.Pump"));
    const DelayedTriggerSpec chain =
        parse("TriggeredNewCardLKICopy", kEndStep, "DB$ LoseLife | Defined$ You | LifeAmount$ 1 | SubAbility$ Return");
    EXPECT_TRUE(chain.supported()) << chain.reasons.join(",").toStdString();
}

namespace
{
DelayedTriggerSpec parseCondition(const QString &extra)
{
    const QString line = QStringLiteral("DB$ DelayedTrigger | Mode$ Phase | Phase$ End of Turn | Execute$ Act | "
                                        "RememberObjects$ Remembered | ConditionDefined$ Remembered | %1")
                             .arg(extra);
    const QMap<QString, QString> svars = {{"Delay", line}, {"Act", "DB$ Destroy | Defined$ Remembered"}};
    return DelayedTriggerSpec::parse(ScriptAbility::parse(line), svars);
}
} // namespace

TEST(DelayedRefsSpec, ConditionPresentNamesASelectorOfTheCarriedCards)
{
    const DelayedTriggerSpec spec = parseCondition("ConditionPresent$ Creature | ConditionCompare$ GE1");
    EXPECT_TRUE(spec.supported()) << spec.reasons.join(",").toStdString();
    EXPECT_EQ(spec.conditionSelector, QString("Creature"));
    EXPECT_TRUE(spec.onlyIfRemembered);
    const DelayedTriggerSpec plain = parseCondition("ConditionPresent$ Card");
    EXPECT_TRUE(plain.supported());
    EXPECT_TRUE(plain.conditionSelector.isEmpty());
}

TEST(DelayedRefsSpec, OtherConditionFormsStayManual)
{
    EXPECT_TRUE(
        parseCondition("ConditionPresent$ Creature | ConditionCompare$ EQ0").reasons.contains("delayed:Condition"));
    EXPECT_TRUE(
        parseCondition("ConditionPresent$ Creature | ConditionZone$ Stack").reasons.contains("delayed:Condition"));
}
