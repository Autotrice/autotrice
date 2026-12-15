// ImmediateTrigger RememberObjects$: which reflexive-trigger chains the support check accepts. The server keeps no
// objects for a reflexive trigger (only the remembered mana value), so a chain that reads what RememberObjects$ would
// carry must stay manual. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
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

TEST(ImmediateRememberSpecTest, ReadsOfCarriedObjectsStayManual)
{
    const char *line = "DB$ ImmediateTrigger | Execute$ Go | RememberObjects$ Targeted";
    for (const char *go : {"DB$ Fight | Defined$ DelayTriggerRemembered | ValidTgts$ Creature.YouDontCtrl",
                           "DB$ Destroy | Defined$ DelayTriggerRememberedLKI",
                           "DB$ CopyPermanent | ValidTgts$ Creature.IsTriggerRemembered | TgtZone$ Exile",
                           "DB$ ChangeZone | Defined$ Remembered | Destination$ Hand"}) {
        const auto chained = chain(go);
        EXPECT_TRUE(reasonsFor(line, nullptr).contains(kKey));
        EXPECT_TRUE(reasonsFor(line, &chained).contains(kKey)) << go;
    }
}

TEST(ImmediateRememberSpecTest, ReadThroughASubAbilityStaysManual)
{
    const char *line = "DB$ ImmediateTrigger | Execute$ Go | RememberObjects$ Targeted";
    QMap<QString, QString> svars{{"Go", "DB$ DealDamage | ValidTgts$ Any | NumDmg$ 2 | SubAbility$ Next"},
                                 {"Next", "DB$ Tap | Defined$ DelayTriggerRemembered"}};
    EXPECT_TRUE(reasonsFor(line, &svars).contains(kKey));
    svars["Next"] = "DB$ Cleanup | ClearRemembered$ True";
    EXPECT_FALSE(reasonsFor(line, &svars).contains(kKey));
}

TEST(ImmediateRememberSpecTest, MissingExecuteChainIsRefused)
{
    const char *line = "DB$ ImmediateTrigger | Execute$ Go | RememberObjects$ Targeted";
    const QMap<QString, QString> empty;
    EXPECT_FALSE(reasonsFor(line, &empty).isEmpty());
    EXPECT_FALSE(reasonsFor("DB$ ImmediateTrigger | RememberObjects$ Targeted", &empty).isEmpty());
}

TEST(ImmediateRememberSpecTest, RememberedManaValueIsTheOneAllowedRead)
{
    const char *line = "DB$ ImmediateTrigger | ConditionDefined$ Remembered | ConditionPresent$ Card | Execute$ Go | "
                       "RememberObjects$ RememberedCard";
    QMap<QString, QString> svars{{"Go", "DB$ DealDamage | ValidTgts$ Any | NumDmg$ X"},
                                 {"X", "TriggerRemembered$CardManaCost"}};
    EXPECT_FALSE(reasonsFor(line, &svars).contains(kKey));
    svars["X"] = "TriggerRemembered$CardPower";
    EXPECT_TRUE(reasonsFor(line, &svars).contains(kKey));
}

TEST(ImmediateRememberSpecTest, TriggeredCardLKICopyNeedsASpellCastTrigger)
{
    // The spell's mana value is only known to the server for a reflexive trigger born inside a SpellCast trigger.
    const char *spell = "Name:Test\nManaCost:1\nTypes:Sorcery\n"
                        "A:SP$ ImmediateTrigger | Execute$ Go | RememberObjects$ TriggeredCardLKICopy\n"
                        "SVar:Go:DB$ DealDamage | ValidTgts$ Any | NumDmg$ 2\n";
    EXPECT_FALSE(cardSupported(spell));
    const char *plain = "Name:Test\nManaCost:1\nTypes:Sorcery\n"
                        "A:SP$ ImmediateTrigger | Execute$ Go | RememberObjects$ Targeted\n"
                        "SVar:Go:DB$ DealDamage | ValidTgts$ Any | NumDmg$ 2\n";
    EXPECT_TRUE(cardSupported(plain));
}
