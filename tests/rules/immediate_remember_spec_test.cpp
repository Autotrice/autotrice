// ImmediateTrigger RememberObjects$: which reflexive-trigger chains the support check accepts. The server keeps no
// objects for a reflexive trigger (only the remembered mana value), so a chain that reads what RememberObjects$ would
// carry must stay manual. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
const QString kKey = QStringLiteral("param:ImmediateTrigger.RememberObjects");

QStringList reasonsFor(const char *line, const QMap<QString, QString> *svars)
{
    return checkAbilityLink(ScriptAbility::parse(QString::fromLatin1(line)), false, svars);
}

QMap<QString, QString> chain(const char *go)
{
    return {{"Go", QString::fromLatin1(go)}};
}

bool cardSupported(const char *text)
{
    const FaceSupport s = checkSupport(CardScript::parse(QString::fromLatin1(text)).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}
} // namespace

TEST(ImmediateRememberSpecTest, UnreadCarriedObjectsAreAccepted)
{
    const auto svars = chain("DB$ DealDamage | ValidTgts$ Any | NumDmg$ 2");
    for (const char *rem : {"Targeted", "ChosenPlayer", "TriggeredPlayer", "TargetedPlayer", "ReplacedSource"}) {
        const QByteArray line = QByteArray("DB$ ImmediateTrigger | Execute$ Go | RememberObjects$ ") + rem;
        EXPECT_FALSE(reasonsFor(line.constData(), &svars).contains(kKey)) << rem;
    }
}

TEST(ImmediateRememberSpecTest, CleanupSubAbilityDoesNotBlockImmediateTrigger)
{
    const char *line = "DB$ ImmediateTrigger | Execute$ Go | RememberObjects$ Targeted";
    const QMap<QString, QString> svars{{"Go", "DB$ DealDamage | ValidTgts$ Any | NumDmg$ 2 | SubAbility$ Next"},
                                       {"Next", "DB$ Cleanup | ClearRemembered$ True"}};
    EXPECT_FALSE(reasonsFor(line, &svars).contains(kKey));
}

TEST(ImmediateRememberSpecTest, MissingExecuteChainIsRefused)
{
    const char *line = "DB$ ImmediateTrigger | Execute$ Go | RememberObjects$ Targeted";
    const QMap<QString, QString> empty;
    EXPECT_FALSE(reasonsFor(line, &empty).isEmpty());
    EXPECT_FALSE(reasonsFor("DB$ ImmediateTrigger | RememberObjects$ Targeted", &empty).isEmpty());
}

TEST(ImmediateRememberSpecTest, RememberedManaValueIsAllowedRead)
{
    const char *line = "DB$ ImmediateTrigger | ConditionDefined$ Remembered | ConditionPresent$ Card | Execute$ Go | "
                       "RememberObjects$ RememberedCard";
    const QMap<QString, QString> svars{{"Go", "DB$ DealDamage | ValidTgts$ Any | NumDmg$ X"},
                                       {"X", "TriggerRemembered$CardManaCost"}};
    EXPECT_FALSE(reasonsFor(line, &svars).contains(kKey));
}

// The shared predicate walks only the Execute$ chain and the SVars it names: an unrelated SVar on the face that
// mentions Remembered is not a carried read.
TEST(ImmediateRememberSpecTest, SharedPredicateIgnoresUnrelatedSVar)
{
    const QMap<QString, QString> uncarried{{"Go", "DB$ GainLife | LifeAmount$ 2"},
                                           {"Unrelated", "DB$ GainLife | LifeAmount$ X"},
                                           {"X", "Remembered$CardPower"}};
    const ImmediateExecuteReads none = immediateExecuteReads("Go", uncarried);
    EXPECT_FALSE(none.carried);
    EXPECT_FALSE(none.cards);
    EXPECT_FALSE(
        reasonsFor("DB$ ImmediateTrigger | Execute$ Go | RememberObjects$ TriggeredCard", &uncarried).contains(kKey));

    const QMap<QString, QString> carried{{"Go", "DB$ GainLife | LifeAmount$ X"},
                                         {"X", "Remembered$CardPower"},
                                         {"Unrelated", "DB$ GainLife | LifeAmount$ 1"}};
    const ImmediateExecuteReads reads = immediateExecuteReads("Go", carried);
    EXPECT_TRUE(reads.carried);
    EXPECT_TRUE(reads.cards);
    EXPECT_TRUE(
        reasonsFor("DB$ ImmediateTrigger | Execute$ Go | RememberObjects$ TriggeredCard", &carried).contains(kKey));
}

// A selector names its SVar inside the stat test (`cmcLEX` -> X, `cmcLEBudget` -> Budget): the shared predicate
// follows that variable too, so the carried mana value read is seen (Argentum Masticore's shape).
TEST(ImmediateRememberSpecTest, SharedPredicateFollowsSelectorNamedSVar)
{
    const QMap<QString, QString> svars{{"Go", "DB$ Destroy | ValidTgts$ Permanent.nonLand+cmcLEX+OppCtrl"},
                                       {"X", "TriggerRemembered$CardManaCost"}};
    const ImmediateExecuteReads reads = immediateExecuteReads("Go", svars);
    EXPECT_TRUE(reads.carried);
    EXPECT_TRUE(reads.cmc);
    EXPECT_TRUE(
        reasonsFor("DB$ ImmediateTrigger | Execute$ Go | RememberObjects$ TriggeredCard", &svars).contains(kKey));
    EXPECT_FALSE(reasonsFor("DB$ ImmediateTrigger | ConditionDefined$ Remembered | ConditionPresent$ Card | "
                            "Execute$ Go | RememberObjects$ Remembered",
                            &svars)
                     .contains(kKey));

    const QMap<QString, QString> named{{"Go", "DB$ Destroy | ValidTgts$ Permanent.nonLand+cmcLEBudget+OppCtrl"},
                                       {"Budget", "TriggerRemembered$CardManaCost"}};
    const ImmediateExecuteReads namedReads = immediateExecuteReads("Go", named);
    EXPECT_TRUE(namedReads.carried);
    EXPECT_TRUE(namedReads.cmc);
    EXPECT_TRUE(
        reasonsFor("DB$ ImmediateTrigger | Execute$ Go | RememberObjects$ TriggeredCard", &named).contains(kKey));
}

// A chain that reaches a DelayedTrigger (and its Execute$ SVar) that reads DelayTriggerRememberedLKI is a carried
// read; a DelayedTrigger whose chain does not read the carried objects is not, even with an unrelated Remembered SVar
// on the face.
TEST(ImmediateRememberSpecTest, SharedPredicateFollowsDelayTriggerRememberedRead)
{
    const QMap<QString, QString> carried{
        {"Go", "DB$ DelayedTrigger | Mode$ Phase | Phase$ End of Turn | Execute$ TrigReturn"},
        {"TrigReturn", "DB$ ChangeZone | Defined$ DelayTriggerRememberedLKI | Origin$ Graveyard | Destination$ Hand"},
        {"Unrelated", "DB$ GainLife | LifeAmount$ X"},
        {"X", "Remembered$CardPower"}};
    const ImmediateExecuteReads reads = immediateExecuteReads("Go", carried);
    EXPECT_TRUE(reads.carried);
    EXPECT_TRUE(reads.delayTrigger);
    EXPECT_TRUE(reads.cards);
    EXPECT_TRUE(
        reasonsFor("DB$ ImmediateTrigger | Execute$ Go | RememberObjects$ TriggeredCard", &carried).contains(kKey));

    const QMap<QString, QString> uncarried{
        {"Go", "DB$ DelayedTrigger | Mode$ Phase | Phase$ End of Turn | Execute$ TrigLife"},
        {"TrigLife", "DB$ GainLife | LifeAmount$ 1"},
        {"Unrelated", "DB$ GainLife | LifeAmount$ X"},
        {"X", "Remembered$CardPower"}};
    EXPECT_FALSE(immediateExecuteReads("Go", uncarried).carried);
    EXPECT_FALSE(
        reasonsFor("DB$ ImmediateTrigger | Execute$ Go | RememberObjects$ TriggeredCard", &uncarried).contains(kKey));
}

TEST(ImmediateRememberSpecTest, TopLevelImmediateTriggerRefusesTriggeredCardLKICopy)
{
    // A top-level SP$ ImmediateTrigger has no triggering spell, so TriggeredCardLKICopy is refused.
    const char *spell = "Name:Test\nManaCost:1\nTypes:Sorcery\n"
                        "A:SP$ ImmediateTrigger | Execute$ Go | RememberObjects$ TriggeredCardLKICopy\n"
                        "SVar:Go:DB$ DealDamage | ValidTgts$ Any | NumDmg$ 2\n";
    EXPECT_FALSE(cardSupported(spell));
    const char *plain = "Name:Test\nManaCost:1\nTypes:Sorcery\n"
                        "A:SP$ ImmediateTrigger | Execute$ Go | RememberObjects$ Targeted\n"
                        "SVar:Go:DB$ DealDamage | ValidTgts$ Any | NumDmg$ 2\n";
    EXPECT_TRUE(cardSupported(plain));
}
