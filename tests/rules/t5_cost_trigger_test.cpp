// t5b-cost-trigger: the trigger root `Cost$` shapes the Unless payment can make (UnlessSpec::fromTriggerCost).
// Scripts are made-up cards in Forge syntax.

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
const char *kDamage = "T:Mode$ DamageDone | ValidSource$ Creature.YouCtrl | ValidTarget$ Player | TriggerZones$ "
                      "Battlefield | Execute$ TrigX | TriggerDescription$ x\n";

QStringList reasonsOf(const char *trigger, const QString &execute, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Test\nPT:1/1\n") +
                         QString::fromLatin1(trigger) + QStringLiteral("SVar:TrigX:") + execute + QLatin1Char('\n') +
                         QString::fromLatin1(extra);
    const CardFace face = CardScript::parse(text).faces[0];
    return face.triggers.isEmpty() ? QStringList{QStringLiteral("(no trigger)")}
                                   : checkTriggerLine(face, face.triggers[0]);
}

/// The trigger `Cost$ <cost>` on @p trigger, as the support check sees it.
QStringList costReasons(const char *trigger, const QString &cost, const char *extra = "")
{
    return reasonsOf(trigger, QStringLiteral("AB$ Draw | NumCards$ 1 | Cost$ ") + cost, extra);
}

bool costSupported(const char *trigger, const QString &cost, const char *extra = "")
{
    return costReasons(trigger, cost, extra).isEmpty();
}

QMap<QString, QString> svarsOf(const char *extra)
{
    QMap<QString, QString> svars;
    for (const QString &line : QString::fromLatin1(extra).split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
        const QString body = line.mid(QStringLiteral("SVar:").size());
        const int colon = body.indexOf(QLatin1Char(':'));
        svars.insert(body.left(colon), body.mid(colon + 1));
    }
    return svars;
}

UnlessSpec specOf(const QString &cost, const char *extra = "")
{
    const QMap<QString, QString> svars = svarsOf(extra);
    const ScriptAbility link =
        UnlessSpec::fromTriggerCost(ScriptAbility::parse(QStringLiteral("AB$ Draw | Cost$ ") + cost));
    return UnlessSpec::parse(link, &svars);
}
} // namespace

TEST(T5CostTrigger, WholeHandDiscardIsPaid)
{
    // `Discard<0/Hand>` is "discard your hand": the number is the hand, not a count to check.
    const UnlessSpec spec = specOf("Discard<0/Hand>");
    EXPECT_TRUE(spec.isSupported()) << spec.unsupported.join(",").toStdString();
    ASSERT_TRUE(spec.hasPart);
    EXPECT_EQ(spec.part.kind, QStringLiteral("Discard"));
    EXPECT_EQ(spec.partText(), QStringLiteral("discard your hand"));
    ASSERT_EQ(spec.paymentLinks().size(), 1);
    const ScriptAbility pay = spec.paymentLinks().first();
    EXPECT_EQ(pay.api, QStringLiteral("Discard"));
    EXPECT_EQ(pay.param(QStringLiteral("Mode")), QStringLiteral("Hand"));
    EXPECT_TRUE(costSupported(kEnters, QStringLiteral("Discard<0/Hand>")));
    // A counted discard still names its number.
    const ScriptAbility counted = specOf("Discard<2/Card>").paymentLink();
    EXPECT_EQ(counted.param(QStringLiteral("NumCards")), QStringLiteral("2"));
}

TEST(T5CostTrigger, SourceIsReturnedOrExiledFromTheGraveyard)
{
    const UnlessSpec back = specOf("Return<1/CARDNAME>");
    EXPECT_TRUE(back.isSupported()) << back.unsupported.join(",").toStdString();
    const ScriptAbility toHand = back.paymentLink();
    EXPECT_EQ(toHand.api, QStringLiteral("ChangeZone"));
    EXPECT_EQ(toHand.param(QStringLiteral("Defined")), QStringLiteral("Self"));
    EXPECT_EQ(toHand.param(QStringLiteral("Origin")), QStringLiteral("Battlefield"));
    EXPECT_EQ(toHand.param(QStringLiteral("Destination")), QStringLiteral("Hand"));
    EXPECT_TRUE(costSupported(kEnters, QStringLiteral("Return<1/CARDNAME>")));

    const UnlessSpec grave = specOf("ExileFromGrave<1/CARDNAME>");
    EXPECT_TRUE(grave.isSupported()) << grave.unsupported.join(",").toStdString();
    const ScriptAbility toExile = grave.paymentLink();
    EXPECT_EQ(toExile.api, QStringLiteral("ChangeZone"));
    EXPECT_EQ(toExile.param(QStringLiteral("Defined")), QStringLiteral("Self"));
    EXPECT_EQ(toExile.param(QStringLiteral("Origin")), QStringLiteral("Graveyard"));
    EXPECT_EQ(toExile.param(QStringLiteral("Destination")), QStringLiteral("Exile"));
    EXPECT_TRUE(costSupported(kEnters, QStringLiteral("ExileFromGrave<1/CARDNAME>")));
}

TEST(T5CostTrigger, GraveyardPickReadsALowercaseTypeWord)
{
    // `ExileFromGrave<2/card>`: Forge writes the type word in lower case; it is the same card set as `Card`.
    const UnlessSpec spec = specOf("ExileFromGrave<2/card>");
    EXPECT_TRUE(spec.isSupported()) << spec.unsupported.join(",").toStdString();
    ASSERT_TRUE(spec.hasPart);
    EXPECT_EQ(spec.part.selector, QStringLiteral("Card"));
    const ScriptAbility pay = spec.paymentLink();
    EXPECT_EQ(pay.api, QStringLiteral("ChangeZone"));
    EXPECT_EQ(pay.param(QStringLiteral("ChangeType")), QStringLiteral("Card"));
    EXPECT_EQ(pay.param(QStringLiteral("ChangeNum")), QStringLiteral("2"));
    EXPECT_EQ(pay.param(QStringLiteral("DefinedPlayer")), QStringLiteral("You"));
    EXPECT_TRUE(costSupported(kEnters, QStringLiteral("ExileFromGrave<2/card>")));
}

TEST(T5CostTrigger, ExileAnyGraveOfTheTriggeredCard)
{
    // "you may exile it": the event card, already in the graveyard on a dies trigger.
    const UnlessSpec spec = specOf("ExileAnyGrave<1/Card.TriggeredCard>");
    EXPECT_TRUE(spec.isSupported()) << spec.unsupported.join(",").toStdString();
    const ScriptAbility pay = spec.paymentLink();
    EXPECT_EQ(pay.api, QStringLiteral("ChangeZone"));
    EXPECT_EQ(pay.param(QStringLiteral("Defined")), QStringLiteral("TriggeredNewCard"));
    EXPECT_EQ(pay.param(QStringLiteral("Origin")), QStringLiteral("Graveyard"));
    EXPECT_EQ(pay.param(QStringLiteral("Destination")), QStringLiteral("Exile"));
    EXPECT_TRUE(costSupported(kDies, QStringLiteral("ExileAnyGrave<1/Card.TriggeredCard>")));
    // No event card in a graveyard: nothing to exile, so the cost stays refused rather than running free.
    EXPECT_FALSE(costSupported(kEnters, QStringLiteral("ExileAnyGrave<1/Card.TriggeredCard>")));
}

TEST(T5CostTrigger, ExileFromHand)
{
    const UnlessSpec card = specOf("ExileFromHand<1/Card>");
    EXPECT_TRUE(card.isSupported()) << card.unsupported.join(",").toStdString();
    const ScriptAbility pay = card.paymentLink();
    EXPECT_EQ(pay.api, QStringLiteral("ChangeZone"));
    EXPECT_EQ(pay.param(QStringLiteral("Origin")), QStringLiteral("Hand"));
    EXPECT_EQ(pay.param(QStringLiteral("Destination")), QStringLiteral("Exile"));
    EXPECT_EQ(pay.param(QStringLiteral("ChangeType")), QStringLiteral("Card"));
    EXPECT_EQ(pay.param(QStringLiteral("ChangeNum")), QStringLiteral("1"));
    EXPECT_TRUE(costSupported(kEnters, QStringLiteral("ExileFromHand<1/Card>")));
    // `All` is any card.
    const UnlessSpec all = specOf("ExileFromHand<1/All>");
    EXPECT_TRUE(all.isSupported()) << all.unsupported.join(",").toStdString();
    EXPECT_EQ(all.paymentLink().param(QStringLiteral("ChangeType")), QStringLiteral("Card"));
    EXPECT_TRUE(costSupported(kEnters, QStringLiteral("ExileFromHand<1/All>")));
}

TEST(T5CostTrigger, RemoveAnyCounterFromTheSource)
{
    const UnlessSpec spec = specOf("RemoveAnyCounter<1/Any/CARDNAME/this creature>");
    EXPECT_TRUE(spec.isSupported()) << spec.unsupported.join(",").toStdString();
    const ScriptAbility pay = spec.paymentLink();
    EXPECT_EQ(pay.api, QStringLiteral("RemoveCounter"));
    EXPECT_EQ(pay.param(QStringLiteral("Defined")), QStringLiteral("Self"));
    EXPECT_EQ(pay.param(QStringLiteral("CounterType")), QStringLiteral("Any"));
    EXPECT_EQ(pay.param(QStringLiteral("CounterNum")), QStringLiteral("1"));
    EXPECT_TRUE(costSupported(kEnters, QStringLiteral("RemoveAnyCounter<1/Any/CARDNAME/this creature>")));
    // The counter type named is not `Any`: another permanent's counters are not read yet.
    EXPECT_FALSE(specOf("RemoveAnyCounter<3/QUEST/Permanent/permanents>").isSupported());
}

TEST(T5CostTrigger, PutCardToLibraryFromGraveyard)
{
    const UnlessSpec spec = specOf("PutCardToLibFromGrave<1/-1/Sorcery;Instant>");
    EXPECT_TRUE(spec.isSupported()) << spec.unsupported.join(",").toStdString();
    const ScriptAbility pay = spec.paymentLink();
    EXPECT_EQ(pay.api, QStringLiteral("ChangeZone"));
    EXPECT_EQ(pay.param(QStringLiteral("Origin")), QStringLiteral("Graveyard"));
    EXPECT_EQ(pay.param(QStringLiteral("Destination")), QStringLiteral("Library"));
    EXPECT_EQ(pay.param(QStringLiteral("LibraryPosition")), QStringLiteral("-1"));
    EXPECT_EQ(pay.param(QStringLiteral("ChangeType")), QStringLiteral("Sorcery,Instant"));
    EXPECT_EQ(pay.param(QStringLiteral("ChangeNum")), QStringLiteral("1"));
    EXPECT_TRUE(costSupported(kEnters, QStringLiteral("PutCardToLibFromGrave<1/-1/Sorcery;Instant>")));
}

TEST(T5CostTrigger, ExiledMoveToGraveKeepsOnlyTheOpponentExilePick)
{
    // The payer picks across the opponents' exile; a card exiled with the source has no planned move to a graveyard,
    // so that form stays manual with its own reason instead of paying the opponent-exile pick.
    EXPECT_TRUE(specOf("ExiledMoveToGrave<1/Card.OppOwn/card>").isSupported());
    const QString exiledWith = QStringLiteral("ExiledMoveToGrave<1/Card.ExiledWithSource/card exiled with CARDNAME>");
    const UnlessSpec source = specOf(exiledWith);
    EXPECT_FALSE(source.isSupported());
    EXPECT_FALSE(costSupported(kEnters, exiledWith));
    EXPECT_TRUE(
        costReasons(kEnters, exiledWith).join(QLatin1Char(' ')).contains(QStringLiteral("trigger-cost:") + exiledWith));
}

TEST(T5CostTrigger, TriggeredSourcesAreReturnedOrSacrificed)
{
    // "return it to its owner's hand": the objects the damage batch came from.
    const UnlessSpec back = specOf("Return<1/Card.TriggeredSources>");
    EXPECT_TRUE(back.isSupported()) << back.unsupported.join(",").toStdString();
    const ScriptAbility toHand = back.paymentLink();
    EXPECT_EQ(toHand.api, QStringLiteral("ChangeZone"));
    EXPECT_EQ(toHand.param(QStringLiteral("Defined")), QStringLiteral("TriggeredSources"));
    EXPECT_EQ(toHand.param(QStringLiteral("Origin")), QStringLiteral("Battlefield"));
    EXPECT_EQ(toHand.param(QStringLiteral("Destination")), QStringLiteral("Hand"));
    EXPECT_TRUE(costSupported(kDamage, QStringLiteral("Return<1/Card.TriggeredSources>")));

    // "sacrifice that creature": the event's source.
    const UnlessSpec sac = specOf("Sac<1/Card.TriggeredSource>");
    EXPECT_TRUE(sac.isSupported()) << sac.unsupported.join(",").toStdString();
    const ScriptAbility pay = sac.paymentLink();
    EXPECT_EQ(pay.api, QStringLiteral("Sacrifice"));
    EXPECT_EQ(pay.param(QStringLiteral("Defined")), QStringLiteral("TriggeredSource"));
    EXPECT_EQ(pay.param(QStringLiteral("SacValid")), QStringLiteral("Permanent"));
    EXPECT_TRUE(costSupported(kDamage, QStringLiteral("Sac<1/Card.TriggeredSource>")));
}

TEST(T5CostTrigger, ShapesThatNeedAnotherSeamStayManual)
{
    // Mana with a repeat count, an unannounced X, CollectEvidence, Forage, Behold and a loyalty counter amount need a
    // payment the Unless path does not plan yet: each keeps its own reason instead of running free.
    const QList<QPair<QString, QString>> refused = {
        {QStringLiteral("Mana<1 G\\NumTimes>"), QStringLiteral("SVar:NumTimes:Count$Valid Artifact.YouCtrl\n")},
        {QStringLiteral("X R"), QStringLiteral("SVar:X:Count$Valid Artifact.YouCtrl\n")},
        {QStringLiteral("X X"), QStringLiteral("SVar:X:Count$Valid Artifact.YouCtrl\n")},
        {QStringLiteral("CollectEvidence<3>"), QString()},
        {QStringLiteral("CollectEvidence<4>"), QString()},
        {QStringLiteral("Forage"), QString()},
        {QStringLiteral("Behold<1/Dragon>"), QString()},
        {QStringLiteral("SubCounter<X/LOYALTY>"), QStringLiteral("SVar:X:Count$Valid Artifact.YouCtrl\n")},
    };
    for (const auto &each : refused) {
        const QByteArray extra = each.second.toLatin1();
        const QStringList reasons = costReasons(kEnters, each.first, extra.constData());
        EXPECT_TRUE(reasons.join(QLatin1Char(' ')).contains(QStringLiteral("trigger-cost:") + each.first))
            << each.first.toStdString() << " -> " << reasons.join(QLatin1Char(',')).toStdString();
        EXPECT_FALSE(specOf(each.first, extra.constData()).isSupported()) << each.first.toStdString();
    }
    // A supported exile followed by an unread part is refused as a whole, naming the whole cost.
    const QStringList mixed =
        costReasons(kDies, QStringLiteral("ExileAnyGrave<1/Card.TriggeredNewCard> CollectEvidence<4>"));
    EXPECT_TRUE(mixed.join(QLatin1Char(' '))
                    .contains(QStringLiteral("trigger-cost:ExileAnyGrave<1/Card.TriggeredNewCard> CollectEvidence<4>")))
        << mixed.join(QLatin1Char(',')).toStdString();
}
