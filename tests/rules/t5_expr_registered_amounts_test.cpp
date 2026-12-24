// T5A-EXPR-REGISTERED: a registered effect family checks its link without the face's SVars, the trigger's scope or
// the chain's target, so a non-integer amount it reads stayed manual unless that API was patched by name. One shared
// post-pass re-judges every `expr:<api>.<key>` reason with the full context. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList linkReasons(const QString &text,
                        const QMap<QString, QString> &svars = {},
                        const TriggerScope &scope = {},
                        bool hasTarget = false)
{
    return checkAbilityLink(ScriptAbility::parse(text), false, &svars, scope, hasTarget);
}
} // namespace

TEST(T5ExprRegisteredAmounts, AComputedBoardCountLiftsARegisteredAmount)
{
    // Investigate's family has no SVars, so it refused every non-integer Num.
    const QMap<QString, QString> svars = {{QStringLiteral("X"), QStringLiteral("Count$Valid Creature.YouCtrl")}};
    EXPECT_FALSE(linkReasons(QStringLiteral("DB$ Investigate | Num$ X"), svars)
                     .contains(QStringLiteral("expr:Investigate.Num")));
    // An amount the server can't count stays manual.
    EXPECT_TRUE(linkReasons(QStringLiteral("DB$ Investigate | Num$ X"),
                            {{QStringLiteral("X"), QStringLiteral("Count$NoSuchThing")}})
                    .contains(QStringLiteral("expr:Investigate.Num")));
}

TEST(T5ExprRegisteredAmounts, ATriggerAmountStandsOnlyWhenTheEventFillsIt)
{
    const QMap<QString, QString> svars = {{QStringLiteral("X"), QStringLiteral("TriggeredCard$CardManaCost")},
                                          {QStringLiteral("Sub"), QStringLiteral("DB$ Draw | NumCards$ 1")}};
    const QString repeat = QStringLiteral("DB$ Repeat | RepeatSubAbility$ Sub | MaxRepeat$ X");
    // The family can't see the trigger, so it refuses the amount.
    EXPECT_TRUE(linkReasons(repeat, svars).contains(QStringLiteral("expr:Repeat.MaxRepeat")));
    // The trigger's event hands the card's mana value over.
    TriggerScope scope;
    scope.hasTriggeredCardFacts = true;
    EXPECT_FALSE(linkReasons(repeat, svars, scope).contains(QStringLiteral("expr:Repeat.MaxRepeat")));
}

TEST(T5ExprRegisteredAmounts, ATargetedAmountStandsWhenTheLinkTargetsOrAnEarlierLinkDid)
{
    const QMap<QString, QString> svars = {{QStringLiteral("X"), QStringLiteral("TargetedPlayer$CardsInLibrary")},
                                          {QStringLiteral("Sub"), QStringLiteral("DB$ Draw | NumCards$ 1")}};
    const QString repeat = QStringLiteral("DB$ Repeat | RepeatSubAbility$ Sub | MaxRepeat$ X");
    // No arrow reaches the counted player yet.
    EXPECT_TRUE(linkReasons(repeat, svars).contains(QStringLiteral("expr:Repeat.MaxRepeat")));
    // This link targets the player whose library is counted.
    EXPECT_FALSE(
        linkReasons(QStringLiteral("DB$ Repeat | ValidTgts$ Player | RepeatSubAbility$ Sub | MaxRepeat$ X"), svars)
            .contains(QStringLiteral("expr:Repeat.MaxRepeat")));
    // Or an earlier link of the chain did.
    EXPECT_FALSE(linkReasons(repeat, svars, {}, true).contains(QStringLiteral("expr:Repeat.MaxRepeat")));
}

TEST(T5ExprRegisteredAmounts, ALibraryPositionCountIsLifted)
{
    const QMap<QString, QString> svars = {{QStringLiteral("X"), QStringLiteral("Count$Valid Plains.YouCtrl")}};
    const QString tuck = QStringLiteral(
        "DB$ ChangeZone | ValidTgts$ Permanent | Origin$ Battlefield | Destination$ Library | LibraryPosition$ X");
    EXPECT_FALSE(linkReasons(tuck, svars).contains(QStringLiteral("expr:ChangeZone.LibraryPosition")));
    // An amount reading a trigger value stays manual where the event doesn't fill it.
    EXPECT_TRUE(linkReasons(tuck, {{QStringLiteral("X"), QStringLiteral("TriggeredCard$CardManaCost")}})
                    .contains(QStringLiteral("expr:ChangeZone.LibraryPosition")));
}

TEST(T5ExprRegisteredAmounts, ACostIsNotAnAmount)
{
    // The X of a Cost$ is not an amount the resolver computes: the post-pass must not lift this.
    CardFace face;
    face.svars.insert(QStringLiteral("X"), QStringLiteral("TargetedObjects$Amount"));
    face.abilities.append(ScriptAbility::parse(
        QStringLiteral("AB$ Animate | Cost$ X G T | ValidTgts$ Land | TargetMin$ 0 | TargetMax$ 4 | Types$ Forest")));
    EXPECT_TRUE(checkSupport(face).abilities[0].reasons.contains(QStringLiteral("expr:Animate.Cost")));
}

TEST(T5ExprRegisteredAmounts, EveryRegisteredFamilyIsCheckedWithItsSvars)
{
    // For every family, an `Amount$ X` whose X counts the board is not refused for lacking SVars.
    const QMap<QString, QString> svars = {{QStringLiteral("X"), QStringLiteral("Count$ResolvedThisTurn")}};
    for (const QString &api : EffectRegistry::instance().apis()) {
        const QStringList reasons = linkReasons(QStringLiteral("DB$ %1 | Amount$ X").arg(api), svars);
        EXPECT_FALSE(reasons.contains(QStringLiteral("expr:%1.Amount").arg(api)))
            << api.toStdString() << ": " << reasons.join(' ').toStdString();
    }
}
