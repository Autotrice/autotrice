// T5a gate activation restrictions: IsPresent$ / PresentCompare$ / PresentZone$ / PresentDefined$ are the
// shared presence gate. On a non-activated link the resolver's LinkGate owns and measures them like a
// ConditionPresent$ gate, except on a spell line where they are the cast restriction (castTimingRefusal); on an
// activated ability the activation command measures them through StaticCondition, so a registered family's parser
// leaves them to it when they are readable. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/link_condition.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/static_condition.h>

using namespace rules;

namespace
{
bool hasReason(const QStringList &reasons, const QString &prefix)
{
    for (const QString &reason : reasons) {
        if (reason == prefix || reason.startsWith(prefix + QLatin1Char(':'))) {
            return true;
        }
    }
    return false;
}

ScriptAbility link(const QString &text)
{
    return ScriptAbility::parse(text);
}

QStringList linkReasons(const QString &text, const QMap<QString, QString> &svars = {})
{
    return checkAbilityLink(link(text), false, &svars);
}

QStringList chainReasons(const QMap<QString, QString> &svars, const QString &text)
{
    CardFace face;
    face.svars = svars;
    return checkAbilityChain(face, link(text));
}
} // namespace

TEST(T5GateActivationRestrictionsA, PresenceOnASpellLinkIsTheCastRestriction)
{
    // "Cast this spell only if you control two or more Vampires": castTimingRefusal measures it when the spell is
    // cast, so the resolve gate leaves it alone and a board change in response can't skip the effect.
    const ScriptAbility destroy =
        link("SP$ Destroy | ValidTgts$ Creature | IsPresent$ Vampire.YouCtrl | PresentCompare$ GE2");
    const LinkGate gate = LinkGate::parse(destroy);
    EXPECT_FALSE(gate.present);
    EXPECT_FALSE(LinkGate::ownsForgePresence(destroy));
    EXPECT_TRUE(LinkGate::without(destroy).has(QStringLiteral("IsPresent")));
    EXPECT_TRUE(LinkGate::without(destroy).has(QStringLiteral("PresentCompare")));
    // The effect itself stays supported: the cast gate is judged where the spell is cast.
    EXPECT_TRUE(linkReasons("SP$ Destroy | ValidTgts$ Creature | IsPresent$ Vampire.YouCtrl | "
                            "PresentCompare$ GE2")
                    .isEmpty());
}

TEST(T5GateActivationRestrictionsA, PresentZoneListAndPresentDefinedAreRead)
{
    const LinkGate zones =
        LinkGate::parse(link("DB$ ChangeZone | IsPresent$ Enchantment.YouOwn | PresentZone$ Graveyard,Exile"));
    EXPECT_TRUE(zones.present);
    EXPECT_TRUE(zones.isSupported()) << zones.reasons.join(' ').toStdString();
    EXPECT_EQ(zones.zone, QStringLiteral("Graveyard,Exile"));

    const LinkGate self = LinkGate::parse(link("DB$ PutCounter | IsPresent$ Card.Self | PresentDefined$ Self"));
    EXPECT_TRUE(self.present);
    EXPECT_TRUE(self.isSupported()) << self.reasons.join(' ').toStdString();
    EXPECT_FALSE(self.onBattlefield);
    EXPECT_EQ(self.defined.kind, DefinedSpec::Kind::Self);
}

TEST(T5GateActivationRestrictionsA, CompanionKeysWithoutIsPresentStayManual)
{
    for (const char *text :
         {"DB$ Draw | PresentCompare$ GE2", "DB$ Draw | PresentZone$ Graveyard", "DB$ Draw | PresentDefined$ Self"}) {
        const LinkGate gate = LinkGate::parse(link(text));
        EXPECT_TRUE(gate.present) << text;
        EXPECT_FALSE(gate.isSupported()) << text;
    }
}

TEST(T5GateActivationRestrictionsA, BothPresenceSpellingsOnOneLinkStayManual)
{
    // One count can't stand for two gates, so LinkGate leaves both spellings to the effect, which refuses the
    // Forge one rather than silently dropping a condition.
    const QStringList reasons =
        linkReasons("DB$ Draw | NumCards$ 1 | IsPresent$ Card.YouCtrl | ConditionPresent$ Card.YouCtrl");
    EXPECT_FALSE(reasons.isEmpty());
    EXPECT_FALSE(
        LinkGate::ownsForgePresence(link("DB$ Draw | IsPresent$ Card.YouCtrl | ConditionPresent$ Card.YouCtrl")));
}

TEST(T5GateActivationRestrictionsA, AnUnreadableSelectorKeepsTheLinkManual)
{
    const LinkGate gate = LinkGate::parse(link("DB$ Draw | IsPresent$ Creature.bogus"));
    EXPECT_TRUE(gate.present);
    EXPECT_FALSE(gate.isSupported());
    EXPECT_FALSE(gate.reasons.isEmpty());
}

TEST(T5GateActivationRestrictionsA, ActivatedPresenceGateIsReadForRegisteredFamilies)
{
    for (const char *text : {"AB$ Animate | Defined$ Self | Power$ 4 | Toughness$ 4 | IsPresent$ Creature.YouCtrl | "
                             "PresentCompare$ EQ0",
                             "AB$ ChangeZone | Defined$ Self | Origin$ Graveyard | Destination$ Battlefield | "
                             "IsPresent$ Creature.YouOwn | PresentZone$ Graveyard | PresentCompare$ GE3",
                             "AB$ ChangeZoneAll | ValidCards$ Card | Origin$ Graveyard | Destination$ Library | "
                             "IsPresent$ Creature.YouCtrl",
                             "AB$ CopySpellAbility | ValidTgts$ Instant | TargetType$ Spell | IsPresent$ Card.Self",
                             "AB$ Dig | DigNum$ 1 | ChangeNum$ All | DestinationZone$ Exile | IsPresent$ Card.Self",
                             "AB$ GainLife | LifeAmount$ 4 | IsPresent$ Creature.YouCtrl",
                             "AB$ SetState | Mode$ Transform | IsPresent$ Card.Self | PresentDefined$ Self",
                             "AB$ Regenerate | IsPresent$ Card.Self"}) {
        const ScriptAbility ability = link(text);
        const QMap<QString, QString> svars;
        const QStringList reasons = checkAbilityLink(ability, false, &svars);
        for (const char *key : {"IsPresent", "PresentCompare", "PresentZone", "PresentDefined"}) {
            EXPECT_FALSE(hasReason(reasons, QStringLiteral("param:%1.%2").arg(ability.api, QLatin1String(key))))
                << text << ": " << reasons.join(' ').toStdString();
        }
    }
}

TEST(T5GateActivationRestrictionsA, ActivatedPresentDefinedIsReadByTheActivationGate)
{
    const ScriptAbility ability = link("AB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1 | "
                                       "IsPresent$ Card.Self | PresentDefined$ Self");
    const QMap<QString, QString> svars;
    const QStringList reasons = checkAbilityLink(ability, false, &svars);
    EXPECT_FALSE(hasReason(reasons, QStringLiteral("param:PutCounter.PresentDefined")))
        << reasons.join(' ').toStdString();
    EXPECT_FALSE(hasReason(reasons, QStringLiteral("param:PutCounter.IsPresent"))) << reasons.join(' ').toStdString();
}

TEST(T5GateActivationRestrictionsA, AnActivatedAbilityKeepsItsPresenceForTheActivationCommand)
{
    // LinkGate must not take an activated ability's presence keys: the activation command reads them through
    // StaticCondition, and it is the only place the "activate only if" condition is enforced.
    const ScriptAbility activated =
        link("AB$ Animate | Defined$ Self | Power$ 4 | Toughness$ 4 | IsPresent$ Creature.YouCtrl | "
             "PresentCompare$ EQ0");
    EXPECT_FALSE(LinkGate::parse(activated).present);
}

TEST(T5GateActivationRestrictionsA, DelayedTriggerHandsPresenceToItsTrigger)
{
    // "At the beginning of the next end step, if that card is still exiled": the keys belong to the trigger
    // line the DelayedTrigger registers, which TriggerSpec reads when it is offered.
    QMap<QString, QString> svars;
    const QString delayed =
        QStringLiteral("DB$ DelayedTrigger | Mode$ Phase | Phase$ End of Turn | Execute$ TrigDraw | "
                       "IsPresent$ Permanent.IsTriggerRemembered | PresentZone$ Exile");
    svars.insert(QStringLiteral("DBDelayed"), delayed);
    svars.insert(QStringLiteral("TrigDraw"), QStringLiteral("DB$ Draw | NumCards$ 1"));
    const QStringList reasons = chainReasons(svars, delayed);
    EXPECT_FALSE(hasReason(reasons, QStringLiteral("param:DelayedTrigger.IsPresent")))
        << reasons.join(' ').toStdString();
    EXPECT_FALSE(hasReason(reasons, QStringLiteral("param:DelayedTrigger.PresentZone")))
        << reasons.join(' ').toStdString();
}
