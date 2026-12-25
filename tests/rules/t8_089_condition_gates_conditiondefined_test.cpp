// t8-089 Condition gates: `ConditionDefined$` forms. One whitelist (LinkGate::definedForm) is shared by the
// generic link gate, the ImmediateTrigger condition reader and the Effect (DelayedTrigger) condition reader, so a
// form the resolve can name as cards is added once. Scripts are made-up Forge syntax; the ImmediateTrigger shapes
// are the ones the coverage dump listed (Ajani, Nacatl Avenger; Yes Man, Personal Securitron).

#include <QMap>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/link_condition.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
const QString kImmediateDefined = QStringLiteral("param:ImmediateTrigger.ConditionDefined");

QStringList reasonsFor(const char *line, const QMap<QString, QString> &svars)
{
    return checkAbilityLink(ScriptAbility::parse(QString::fromLatin1(line)), false, &svars);
}

QMap<QString, QString> chain(const char *go)
{
    return {{"Go", QString::fromLatin1(go)}};
}

LinkGate gate(const char *text)
{
    return LinkGate::parse(ScriptAbility::parse(text));
}

DelayedTriggerSpec delayed(const QString &remember, const QString &condition)
{
    const QString line = QStringLiteral("DB$ DelayedTrigger | Mode$ Phase | Phase$ End of Turn | Execute$ Act | "
                                        "RememberObjects$ %1 | %2")
                             .arg(remember, condition);
    const QMap<QString, QString> svars = {{"Delay", line}, {"Act", "DB$ Destroy | Defined$ Remembered"}};
    return DelayedTriggerSpec::parse(ScriptAbility::parse(line), svars);
}
} // namespace

TEST(T8_089ConditionDefined, ImmediateTriggerWithoutConditionDefinedCountsTheBattlefield)
{
    // Ajani, Nacatl Avenger: a bare ConditionPresent$ on an ImmediateTrigger counts the board, not the remembered
    // cards. No ConditionDefined$ is not a reason.
    const auto svars = chain("DB$ DealDamage | NumDmg$ X | ValidTgts$ Any");
    const QStringList reasons = reasonsFor("DB$ ImmediateTrigger | Execute$ Go | TriggerAmount$ Remembered$Amount | "
                                           "ConditionPresent$ Permanent.Red+YouCtrl+Other",
                                           svars);
    EXPECT_FALSE(reasons.contains(kImmediateDefined)) << reasons.join(",").toStdString();
}

TEST(T8_089ConditionDefined, ImmediateTriggerReadsSelfButNotWhoControlsItAfterAnEarlierStep)
{
    // Yes Man, Personal Securitron: `Self` is the source permanent, but who controls it is read before the target
    // opponent has gained control, so the condition stays manual.
    const auto svars = chain("DB$ Draw | NumCards$ 2");
    const QStringList reasons =
        reasonsFor("DB$ ImmediateTrigger | ConditionDefined$ Self | ConditionPresent$ Card.ControlledBy ParentTarget | "
                   "Execute$ Go",
                   svars);
    EXPECT_FALSE(reasons.contains(kImmediateDefined)) << reasons.join(",").toStdString();
    EXPECT_TRUE(reasons.contains(QStringLiteral("param:ImmediateTrigger.ConditionPresent")))
        << reasons.join(",").toStdString();
}

TEST(T8_089ConditionDefined, ImmediateTriggerAcceptsTheFormsItsHandlerReads)
{
    const auto svars = chain("DB$ Draw | NumCards$ 1");
    for (const char *form : {"Self", "RememberedCard", "ChosenCard", "Sacrificed", "Imprinted"}) {
        const QByteArray line =
            QByteArray("DB$ ImmediateTrigger | Execute$ Go | ConditionDefined$ ") + form + " | ConditionPresent$ Card";
        EXPECT_FALSE(reasonsFor(line.constData(), svars).contains(kImmediateDefined)) << form;
    }
}

TEST(T8_089ConditionDefined, ImmediateTriggerRefusesFormsNothingReads)
{
    const auto svars = chain("DB$ Draw | NumCards$ 1");
    EXPECT_TRUE(
        reasonsFor("DB$ ImmediateTrigger | Execute$ Go | ConditionDefined$ Bogus | ConditionPresent$ Card", svars)
            .contains(kImmediateDefined));
    for (const char *form : {"TriggeredCard", "TriggeredCardLKICopy", "Discarded", "Targeted"}) {
        const QByteArray line =
            QByteArray("DB$ ImmediateTrigger | Execute$ Go | ConditionDefined$ ") + form + " | ConditionPresent$ Card";
        EXPECT_TRUE(reasonsFor(line.constData(), svars).contains(kImmediateDefined)) << form;
    }
    // ImprintedController names no cards the resolve can hand over.
    EXPECT_TRUE(reasonsFor("DB$ ImmediateTrigger | Execute$ Go | ConditionDefined$ ImprintedController | "
                           "ConditionPresent$ Card",
                           svars)
                    .contains(kImmediateDefined));
}

TEST(T8_089ConditionDefined, ImmediateTriggerRememberedLKIReadsOnlyASelectorThatSurvivesTheMove)
{
    const auto svars = chain("DB$ Draw | NumCards$ 1");
    EXPECT_FALSE(
        reasonsFor("DB$ ImmediateTrigger | Execute$ Go | ConditionDefined$ RememberedLKI | ConditionPresent$ Card",
                   svars)
            .contains(kImmediateDefined));
    // Attacking is last-known state the server does not keep for a departed card.
    EXPECT_TRUE(reasonsFor("DB$ ImmediateTrigger | Execute$ Go | ConditionDefined$ RememberedLKI | "
                           "ConditionPresent$ Creature.attacking",
                           svars)
                    .contains(kImmediateDefined));
}

TEST(T8_089ConditionDefined, DefinedFormIsOneWhitelist)
{
    EXPECT_TRUE(LinkGate::definedForm(QStringLiteral("Self")));
    EXPECT_TRUE(LinkGate::definedForm(QStringLiteral("ChosenCard")));
    EXPECT_TRUE(LinkGate::definedForm(QStringLiteral("Discarded")));
    EXPECT_TRUE(LinkGate::definedForm(QStringLiteral("Sacrificed")));
    EXPECT_TRUE(LinkGate::definedForm(QStringLiteral("TriggeredCardLKICopy")));
    EXPECT_TRUE(LinkGate::definedForm(QStringLiteral("RememberedLKI")));
    EXPECT_FALSE(LinkGate::definedForm(QStringLiteral("Bogus")));
    EXPECT_FALSE(LinkGate::definedForm(QStringLiteral("ImprintedController")));
    // A stack object is only the spell a SpellCast trigger is about.
    EXPECT_TRUE(LinkGate::definedForm(QStringLiteral("TriggeredSpellAbility")));
    EXPECT_FALSE(LinkGate::definedForm(QStringLiteral("Parent")));
}

TEST(T8_089ConditionDefined, TheGenericGateReadsTheSharedForms)
{
    const LinkGate self = gate("DB$ DealDamage | NumDmg$ 1 | ConditionDefined$ Self | ConditionPresent$ Card");
    EXPECT_TRUE(self.present);
    EXPECT_TRUE(self.isSupported()) << self.reasons.join(',').toStdString();
    EXPECT_EQ(self.defined.kind, DefinedSpec::Kind::Self);
    const LinkGate chosen = gate("DB$ DealDamage | NumDmg$ 1 | ConditionDefined$ ChosenCard | ConditionPresent$ Card");
    EXPECT_TRUE(chosen.isSupported()) << chosen.reasons.join(',').toStdString();
    const LinkGate bogus = gate("DB$ DealDamage | NumDmg$ 1 | ConditionDefined$ Bogus | ConditionPresent$ Card");
    EXPECT_FALSE(bogus.isSupported());
    EXPECT_TRUE(bogus.reasons.contains(QStringLiteral("defined:Bogus"))) << bogus.reasons.join(',').toStdString();
}

TEST(T8_089ConditionDefined, DelayedTriggerConditionDefinedMaySpellTheCarriedCardAsLKI)
{
    // ConditionDefined$ TriggeredCard and RememberObjects$ TriggeredCardLKICopy name the same event card.
    const DelayedTriggerSpec lki = delayed("TriggeredCardLKICopy", "ConditionDefined$ TriggeredCard | "
                                                                   "ConditionPresent$ Card");
    EXPECT_TRUE(lki.supported()) << lki.reasons.join(',').toStdString();
    EXPECT_TRUE(lki.conditionSelector.isEmpty()); // `Card` is the default selector
    const DelayedTriggerSpec plain =
        delayed("TriggeredCard", "ConditionDefined$ TriggeredCard | ConditionPresent$ Card");
    EXPECT_TRUE(plain.supported()) << plain.reasons.join(',').toStdString();
}

TEST(T8_089ConditionDefined, DelayedTriggerConditionDefinedStillRefusesAnotherCarriedSet)
{
    // TriggeredNewCard is a different object (the card in its new zone): not the one the condition names.
    const DelayedTriggerSpec spec =
        delayed("TriggeredNewCardLKICopy", "ConditionDefined$ TriggeredCard | ConditionPresent$ Card");
    EXPECT_FALSE(spec.supported());
    EXPECT_TRUE(spec.reasons.contains(QStringLiteral("delayed:Condition"))) << spec.reasons.join(',').toStdString();
}

TEST(T8_089ConditionDefined, DelayedTriggerConditionDefinedComparesMoreThanTheDefinedKind)
{
    // Same kind, different set: the filter narrows the remembered cards, so the unfiltered set must not be judged.
    EXPECT_TRUE(delayed("Remembered", "ConditionDefined$ Remembered.Creature | ConditionPresent$ Artifact")
                    .reasons.contains(QStringLiteral("delayed:Condition")));
    // ParentTarget is the previous link's target, Targeted this link's.
    EXPECT_TRUE(delayed("Targeted", "ConditionDefined$ ParentTarget | ConditionPresent$ Card")
                    .reasons.contains(QStringLiteral("delayed:Condition")));
    // The plural spelling names every object of the event, not the one.
    EXPECT_TRUE(delayed("TriggeredAttackerLKICopy", "ConditionDefined$ TriggeredAttackers | ConditionPresent$ Card")
                    .reasons.contains(QStringLiteral("delayed:Condition")));
    // The LKI twin is the one spelling allowed to differ.
    EXPECT_TRUE(delayed("Remembered", "ConditionDefined$ RememberedLKI | ConditionPresent$ Card").supported());
}
