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
                                                 {"TriggeredCardLKICopy", Object::Card},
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
    for (const char *form : {"TriggeredSource", "TriggeredBlockersLKICopy"}) {
        EXPECT_TRUE(parse(form, kEndStep, kDestroy).reasons.contains(QString("delayed:RememberObjects.") + form))
            << form;
    }
    // A `&` list of event card and player is carried as two parts.
    const DelayedTriggerSpec both = parse("TriggeredNewCardLKICopy & TriggeredCardOwner", kEndStep, kDestroy);
    EXPECT_TRUE(both.remembersCards());
    EXPECT_TRUE(both.remembersPlayers());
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
    const QString mill = QStringLiteral("DB$ Mill | Defined$ Remembered | NumCards$ 1");
    EXPECT_TRUE(
        parse("TriggeredAttackerLKICopy", kEndStep, mill).reasons.contains("delayed:RememberObjects.Execute.Mill"));
    EXPECT_FALSE(parse("Targeted", kEndStep, mill).reasons.contains("delayed:RememberObjects.Execute.Mill"));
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
        parseCondition("ConditionPresent$ Creature | ConditionZone$ Command").reasons.contains("delayed:Condition"));
}

namespace
{
DelayedTriggerSpec parseChainCondition(const QString &extra, const QString &execute)
{
    const QString line = QStringLiteral("DB$ DelayedTrigger | Mode$ Phase | Phase$ End of Turn | Execute$ Act | "
                                        "ConditionDefined$ Remembered | %1")
                             .arg(extra);
    const QMap<QString, QString> svars = {{"Delay", line}, {"Act", execute}};
    return DelayedTriggerSpec::parse(ScriptAbility::parse(line), svars);
}
const QString kBounce =
    QStringLiteral("DB$ ChangeZone | Origin$ Battlefield | Destination$ Hand | Hidden$ True | Mandatory$ True | "
                   "ChangeType$ Land.YouCtrl");
} // namespace

TEST(DelayedRefsSpec, ConditionOnTheChainsRememberedCardsNeedsNoRememberObjects)
{
    // "if a land was put onto the battlefield this way, return a land at the next end step": the chain's own
    // remembered cards decide whether the trigger is registered; it carries none.
    const DelayedTriggerSpec spec = parseChainCondition("ConditionPresent$ Card", kBounce);
    EXPECT_TRUE(spec.supported()) << spec.reasons.join(",").toStdString();
    EXPECT_TRUE(spec.onlyIfRemembered);
    EXPECT_TRUE(spec.conditionOnChain);
    EXPECT_TRUE(spec.rememberObjects.isEmpty());
}

TEST(DelayedRefsSpec, ConditionOnTheChainWithRememberedLKICarriesTheCards)
{
    const DelayedTriggerSpec spec =
        parseChainCondition("ConditionPresent$ Card | RememberObjects$ RememberedLKI | ThisTurn$ True", kBounce);
    EXPECT_TRUE(spec.supported()) << spec.reasons.join(",").toStdString();
    EXPECT_FALSE(spec.conditionOnChain) << "the carried cards are the ones the condition reads";
    EXPECT_TRUE(spec.onlyIfRemembered);
}

TEST(DelayedRefsSpec, ChainConditionOtherFormsStayManual)
{
    EXPECT_TRUE(parseChainCondition("ConditionPresent$ Card | ConditionCompare$ EQ0", kBounce)
                    .reasons.contains("delayed:Condition"));
    EXPECT_TRUE(parseChainCondition("ConditionPresent$ Card | ConditionZone$ Command", kBounce)
                    .reasons.contains("delayed:Condition"));
    // RememberObjects$ fills the same remembered set the condition reads
    EXPECT_TRUE(parseChainCondition("ConditionPresent$ Card | RememberObjects$ Targeted", kBounce).supported());
}

namespace
{
DelayedTriggerSpec parseLeaves(const QString &valid, const QString &remember)
{
    const QString line =
        QStringLiteral("DB$ DelayedTrigger | Mode$ ChangesZone | ValidCard$ %1 | Origin$ Battlefield | "
                       "Destination$ Any | Execute$ Act%2")
            .arg(valid, remember.isEmpty() ? QString() : QStringLiteral(" | RememberObjects$ ") + remember);
    const QMap<QString, QString> svars = {{"Delay", line}, {"Act", "DB$ Destroy | Defined$ Remembered"}};
    return DelayedTriggerSpec::parse(ScriptAbility::parse(line), svars);
}
} // namespace

TEST(DelayedRefsSpec, TheSourceLeavingTheBattlefieldSetsOffACarryingTrigger)
{
    // "when this Aura leaves the battlefield, destroy that creature": the watched card is the link's own source.
    for (const char *valid : {"Card.Self", "Card.StrictlySelf"}) {
        for (const char *remember : {"Targeted", "RememberedLKI"}) {
            const DelayedTriggerSpec spec = parseLeaves(valid, remember);
            EXPECT_TRUE(spec.supported()) << valid << "/" << remember << ": " << spec.reasons.join(",").toStdString();
        }
    }
}

TEST(DelayedRefsSpec, TheSourceLeavingWithNothingCarriedOrAnotherFilterStaysManual)
{
    EXPECT_TRUE(parseLeaves("Card.Self", QString()).reasons.contains("delayed:ChangesZone.ValidCard"));
    EXPECT_TRUE(parseLeaves("Creature.Other", "Targeted").reasons.contains("delayed:ChangesZone.ValidCard"));
    EXPECT_TRUE(parseLeaves("Card.Self+YouCtrl", "Targeted").reasons.contains("delayed:ChangesZone.ValidCard"));
}

namespace
{
QStringList effectReasons(const QString &link, const QString &trigger, const QString &chain)
{
    const QMap<QString, QString> svars = {{"T", trigger}, {"Act", chain}};
    return EffectStaticSpec::parse(ScriptAbility::parse(link), svars).reasons;
}
const QString kRememberLink =
    QStringLiteral("DB$ Effect | Triggers$ T | RememberObjects$ Targeted | ValidTgts$ Creature");
const QString kAttackT = QStringLiteral("Mode$ Attacks | ValidCard$ Creature.IsRemembered | Execute$ Act");
const QString kEotT = QStringLiteral("Mode$ Phase | Phase$ End of Turn | Execute$ Act");
const QString kBuff = QStringLiteral("DB$ PutCounter | Defined$ Remembered | CounterType$ P1P1 | CounterNum$ 1");
} // namespace

TEST(DelayedRefsSpec, AnEffectTriggerChainMayReadTheCardsTheEffectRemembers)
{
    // The chain of a trigger that names the set (an attack of the remembered creature) and of one that does not (the
    // end step) both read `Remembered`: the server seeds the offer with the entry's set.
    const QStringList attack = effectReasons(kRememberLink, kAttackT, kBuff);
    EXPECT_FALSE(attack.contains("trigger:remembered")) << attack.join(",").toStdString();
    EXPECT_TRUE(attack.isEmpty()) << attack.join(",").toStdString();
    const QStringList eot = effectReasons(kRememberLink, kEotT, kBuff);
    EXPECT_TRUE(eot.isEmpty()) << eot.join(",").toStdString();
}

TEST(DelayedRefsSpec, AChainReadingASetTheLinkDoesNotKeepStaysManual)
{
    // No RememberObjects$: nothing to seed. A remembered player is not a card.
    EXPECT_FALSE(effectReasons("DB$ Effect | Triggers$ T", kEotT, kBuff).isEmpty());
    EXPECT_TRUE(effectReasons("DB$ Effect | Triggers$ T | RememberObjects$ TriggeredPlayer", kEotT, kBuff)
                    .contains("trigger:remembered"));
}
