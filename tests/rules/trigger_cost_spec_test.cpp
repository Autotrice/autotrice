// P3d1: trigger costs the Unless payment can make: ExileAnyGrave<1/Card.TriggeredNewCard>, Draw<X/You> and
// ExiledMoveToGrave<N/Card.OppOwn>. The rest stay refused. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/unless_spec.h>

using namespace rules;

namespace
{
const char *kDies = "T:Mode$ ChangesZone | ValidCard$ Card.Self | Origin$ Battlefield | Destination$ Graveyard | "
                    "Execute$ TrigX | TriggerDescription$ x\n";
const char *kEnters = "T:Mode$ ChangesZone | ValidCard$ Card.Self | Origin$ Any | Destination$ Battlefield | "
                      "Execute$ TrigX | TriggerDescription$ x\n";
const char *kAttacks = "T:Mode$ Attacks | ValidCard$ Card.Self | Execute$ TrigX | TriggerDescription$ x\n";

QStringList reasonsOf(const char *trigger, const char *execute, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Test\nPT:1/1\n") +
                         QString::fromLatin1(trigger) + QStringLiteral("SVar:TrigX:") + QString::fromLatin1(execute) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const CardFace face = CardScript::parse(text).faces[0];
    return face.triggers.isEmpty() ? QStringList{QStringLiteral("(no trigger)")}
                                   : checkTriggerLine(face, face.triggers[0]);
}

bool triggerSupported(const char *trigger, const char *execute, const char *extra = "")
{
    return reasonsOf(trigger, execute, extra).isEmpty();
}

UnlessSpec specOf(const char *cost, const char *extra = "")
{
    const QMap<QString, QString> svars = {{QStringLiteral("X"), QStringLiteral("Count$Valid Artifact.YouCtrl")}};
    const ScriptAbility link = UnlessSpec::fromTriggerCost(ScriptAbility::parse(
        QStringLiteral("AB$ Draw | Cost$ %1 %2").arg(QString::fromLatin1(cost), QString::fromLatin1(extra))));
    return UnlessSpec::parse(link, &svars);
}
} // namespace

TEST(TriggerCostSpec, ExileAnyGraveOfTheTriggeredCard)
{
    // "When this dies, you may exile it. If you do, ...": the cost exiles the card the trigger is about.
    const UnlessSpec spec = specOf("ExileAnyGrave<1/Card.TriggeredNewCard>");
    EXPECT_TRUE(spec.isSupported()) << spec.unsupported.join(",").toStdString();
    ASSERT_TRUE(spec.hasPart);
    EXPECT_EQ(spec.part.kind, QStringLiteral("ExileAnyGrave"));
    const ScriptAbility pay = spec.paymentLink();
    EXPECT_EQ(pay.api, QStringLiteral("ChangeZone"));
    EXPECT_EQ(pay.param(QStringLiteral("Origin")), QStringLiteral("Graveyard"));
    EXPECT_EQ(pay.param(QStringLiteral("Destination")), QStringLiteral("Exile"));
    EXPECT_TRUE(pay.param(QStringLiteral("Defined")).startsWith(QStringLiteral("TriggeredNewCard")));
    EXPECT_TRUE(triggerSupported(kDies, "AB$ Draw | Cost$ ExileAnyGrave<1/Card.TriggeredNewCard> | NumCards$ 1"));
    EXPECT_TRUE(triggerSupported(kDies,
                                 "AB$ ChangeZone | Cost$ ExileAnyGrave<1/Card.TriggeredNewCard> | Origin$ Library | "
                                 "Destination$ Battlefield | ChangeType$ Enchantment.YouOwn | ChangeNum$ 1"));
}

TEST(TriggerCostSpec, ExileAnyGraveNeedsAnEventCard)
{
    // A trigger that hands over no card has nothing to exile; other selectors are not this form.
    EXPECT_FALSE(triggerSupported(kAttacks, "AB$ Draw | Cost$ ExileAnyGrave<1/Card.TriggeredNewCard> | NumCards$ 1"));
    EXPECT_TRUE(reasonsOf(kAttacks, "AB$ Draw | Cost$ ExileAnyGrave<1/Card.TriggeredNewCard> | NumCards$ 1")
                    .join(QLatin1Char(' '))
                    .contains(QStringLiteral("trigger-cost:")));
    EXPECT_FALSE(triggerSupported(kDies, "AB$ Draw | Cost$ ExileAnyGrave<1/Creature> | NumCards$ 1"));
    EXPECT_FALSE(triggerSupported(kDies, "AB$ Draw | Cost$ ExileAnyGrave<2/Card.TriggeredNewCard> | NumCards$ 1"));
}

TEST(TriggerCostSpec, ExiledMoveToGravePicksAcrossOpponentsExile)
{
    // "Put a card an opponent owns from exile into its owner's graveyard": a hidden exile pick to the graveyard.
    const UnlessSpec spec = specOf("ExiledMoveToGrave<1/Card.OppOwn/card an opponent owns>");
    EXPECT_TRUE(spec.isSupported()) << spec.unsupported.join(",").toStdString();
    ASSERT_TRUE(spec.hasPart);
    const ScriptAbility pay = spec.paymentLink();
    EXPECT_EQ(pay.api, QStringLiteral("ChangeZone"));
    EXPECT_EQ(pay.param(QStringLiteral("Origin")), QStringLiteral("Exile"));
    EXPECT_EQ(pay.param(QStringLiteral("Destination")), QStringLiteral("Graveyard"));
    EXPECT_EQ(pay.param(QStringLiteral("ChangeType")), QStringLiteral("Card.OppOwn"));
    EXPECT_TRUE(checkAbilityLink(pay).isEmpty()) << checkAbilityLink(pay).join(",").toStdString();
    EXPECT_TRUE(triggerSupported(kEnters, "AB$ Draw | NumCards$ 1 | Cost$ ExiledMoveToGrave<1/Card.OppOwn/card>"));
    EXPECT_TRUE(triggerSupported(kEnters, "AB$ Draw | NumCards$ 1 | Cost$ ExiledMoveToGrave<2/Card.OppOwn/card>"));
}

TEST(TriggerCostSpec, ExiledMoveToGraveOtherShapesStayRefused)
{
    // Another selector, a variable amount, or another payer is not this form.
    EXPECT_FALSE(specOf("ExiledMoveToGrave<1/Card.YouOwn/card>").isSupported());
    EXPECT_FALSE(triggerSupported(kEnters, "AB$ Draw | NumCards$ 1 | Cost$ ExiledMoveToGrave<1/Card/card>"));
    EXPECT_FALSE(triggerSupported(kEnters, "AB$ Draw | NumCards$ 1 | Cost$ ExiledMoveToGrave<X/Card.OppOwn/card>",
                                  "SVar:X:Count$Valid Artifact.YouCtrl\n"));
    // The pick itself stays refused when it keeps the cards exiled or takes them for itself. #2215 reads any exile
    // pick into its owner's graveyard (Binding Negotiation), so a pick that isn't opponent-only is read as a link now;
    // the cost above still needs the OppOwn form, and a pick that also taps stays refused.
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("DB$ ChangeZone | Origin$ Exile | Destination$ Graveyard | "
                                                      "Hidden$ True | ChangeType$ Card | ChangeNum$ 1"))
                    .isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ ChangeZone | Origin$ Exile | Destination$ Graveyard | "
                                                       "Hidden$ True | ChangeType$ Card.OppOwn | ChangeNum$ 1 | "
                                                       "Tapped$ True"))
                     .isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ ChangeZone | Origin$ Exile | Destination$ Graveyard | "
                                                       "Hidden$ True | ChangeType$ Card.OppOwn | ChangeNum$ 1 | "
                                                       "GainControl$ True"))
                     .isEmpty());
}

TEST(TriggerCostSpec, DrawVariableAmount)
{
    // `Draw<X/You>`: the payer draws as many cards as the SVar counts.
    const UnlessSpec spec = specOf("Draw<X/You>");
    EXPECT_TRUE(spec.isSupported()) << spec.unsupported.join(",").toStdString();
    ASSERT_TRUE(spec.hasPart);
    EXPECT_EQ(spec.part.kind, QStringLiteral("Draw"));
    EXPECT_TRUE(UnlessSpec::isVariableAmount(spec.part));
    EXPECT_TRUE(triggerSupported(kEnters, "AB$ LoseLife | Defined$ You | LifeAmount$ X | Cost$ Draw<X/You>",
                                 "SVar:X:Count$Valid Artifact.YouCtrl\n"));
    // An X the server can't read stays manual with the same reason as before.
    EXPECT_FALSE(triggerSupported(kEnters, "AB$ LoseLife | Defined$ You | LifeAmount$ 1 | Cost$ Draw<Z/You>"));
}

TEST(TriggerCostSpec, ForageIsReadAsATriggersOwnCost)
{
    // Forage is a choice of two payments: the server asks which one when it pays the trigger's cost (#3896).
    const UnlessSpec spec = specOf("Forage");
    EXPECT_TRUE(spec.isSupported()) << spec.unsupported.join(",").toStdString();
    EXPECT_TRUE(triggerSupported(kAttacks, "AB$ PutCounter | Cost$ Forage | CounterType$ P1P1 | CounterNum$ 2"));
}

TEST(TriggerCostSpec, StaysRefused)
{
    // The forms outside this slice keep their reason.
    const QStringList reasons = reasonsOf(kEnters, "AB$ Draw | NumCards$ 1 | Cost$ CollectEvidence<X>");
    EXPECT_TRUE(reasons.join(QLatin1Char(' ')).contains(QStringLiteral("trigger-cost:CollectEvidence<X>")));
    // A literal amount is paid with a graveyard pick.
    EXPECT_TRUE(triggerSupported(kEnters, "AB$ Draw | NumCards$ 1 | Cost$ CollectEvidence<4>"));
}
