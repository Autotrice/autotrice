// t5b-cost-unless: the UnlessCost shapes an ordinary (non-trigger) unless link can pay: one mana cost with one
// non-mana part, Draw<N/Player.X>, PutCardToLibFromHand, and SVar amounts. Scripts are made-up cards in Forge syntax.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/unless_spec.h>

using namespace rules;

namespace
{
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

UnlessSpec specOf(const QString &cost, const char *extra = "", const QString &link = QStringLiteral("DB$ Draw"))
{
    const QMap<QString, QString> svars = svarsOf(extra);
    return UnlessSpec::parse(ScriptAbility::parse(link + QStringLiteral(" | UnlessCost$ ") + cost), &svars);
}

QStringList faceReasons(const QString &ability, const char *extra = "")
{
    const QString text =
        QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:%1\n%2").arg(ability, QString::fromLatin1(extra));
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.isEmpty() ? QStringList{QStringLiteral("(no ability)")} : s.abilities[0].reasons;
}
} // namespace

TEST(T5CostUnless, ManaAndOnePartIsOneWholeCost)
{
    // `{1} and 1 life`: the mana is paid from the pool and the life through the LoseLife link.
    const UnlessSpec pay = specOf(QStringLiteral("1 PayLife<1>"));
    ASSERT_TRUE(pay.isSupported()) << pay.unsupported.join(",").toStdString();
    EXPECT_TRUE(pay.hasPart);
    EXPECT_TRUE(pay.hasMana);
    EXPECT_EQ(pay.part.kind, QStringLiteral("PayLife"));
    EXPECT_EQ(pay.partText(), QStringLiteral("1 life"));
    EXPECT_FALSE(pay.cost.mana.shards.isEmpty());
    const ScriptAbility life = pay.paymentLink();
    EXPECT_EQ(life.api, QStringLiteral("LoseLife"));
    EXPECT_EQ(life.param(QStringLiteral("Defined")), QStringLiteral("You"));
    EXPECT_EQ(life.param(QStringLiteral("LifeAmount")), QStringLiteral("1"));
    // The same with a coloured mana cost, and on a Counter link whose payer is its target's controller.
    EXPECT_TRUE(specOf(QStringLiteral("B PayLife<1>")).isSupported());
    const UnlessSpec counter =
        specOf(QStringLiteral("1 PayLife<1>"), "", QStringLiteral("DB$ Counter | TargetType$ Spell | ValidTgts$ Card"));
    EXPECT_TRUE(counter.isSupported()) << counter.unsupported.join(",").toStdString();
}

TEST(T5CostUnless, ManaAndSourceSacrifice)
{
    // Cumulative upkeep `Sac<1/CARDNAME> 2 G G`: sacrifice the source and pay the mana.
    const UnlessSpec spec = specOf(QStringLiteral("Sac<1/CARDNAME> 2 G G"));
    ASSERT_TRUE(spec.isSupported()) << spec.unsupported.join(",").toStdString();
    EXPECT_TRUE(spec.hasMana);
    EXPECT_EQ(spec.part.kind, QStringLiteral("Sac"));
    const ScriptAbility pay = spec.paymentLink();
    EXPECT_EQ(pay.api, QStringLiteral("Sacrifice"));
    EXPECT_EQ(pay.param(QStringLiteral("Defined")), QStringLiteral("Self"));
}

TEST(T5CostUnless, MoreThanOnePartOrATakenXStaysManual)
{
    // Two parts, with or without mana, are not asked as one cost.
    EXPECT_FALSE(specOf(QStringLiteral("PayLife<1> PayLife<1>")).isSupported());
    EXPECT_FALSE(specOf(QStringLiteral("1 PayLife<1> Draw<1/You>")).isSupported());
    // A free X the payer would pick is only asked for a trigger's own cost.
    EXPECT_FALSE(specOf(QStringLiteral("PayLife<X>"), "SVar:X:Count$xPaid\n").isSupported());
}

TEST(T5CostUnless, DrawNamesThePlayerWhoDraws)
{
    const UnlessSpec activator = specOf(QStringLiteral("Draw<1/Player.Activator>"));
    ASSERT_TRUE(activator.isSupported()) << activator.unsupported.join(",").toStdString();
    EXPECT_EQ(activator.paymentLink().api, QStringLiteral("Draw"));
    EXPECT_EQ(activator.paymentLink().param(QStringLiteral("Defined")), QStringLiteral("You"));
    // Shakedown Heavy: the defending player is the payer, but Player.Activator is the caster, who draws.
    const UnlessSpec defending = specOf(QStringLiteral("Draw<1/Player.Activator>"), "",
                                        QStringLiteral("DB$ Draw | UnlessPayer$ DefendingPlayer"));
    ASSERT_TRUE(defending.isSupported()) << defending.unsupported.join(",").toStdString();
    EXPECT_EQ(defending.payerText, QStringLiteral("TriggeredDefendingPlayer"));
    EXPECT_EQ(defending.paymentLink().param(QStringLiteral("Defined")), QStringLiteral("You"));
    // Development: any opponent pays, the caster draws.
    const UnlessSpec opponent = specOf(QStringLiteral("Draw<1/Player.Activator>"), "",
                                       QStringLiteral("DB$ Draw | UnlessPayer$ Player.Opponent"));
    ASSERT_TRUE(opponent.isSupported()) << opponent.unsupported.join(",").toStdString();
    EXPECT_EQ(opponent.paymentLink().param(QStringLiteral("Defined")), QStringLiteral("You"));

    const UnlessSpec triggered = specOf(QStringLiteral("Draw<1/Player.TriggeredPlayer>"), "",
                                        QStringLiteral("DB$ Draw | UnlessPayer$ TriggeredPlayer"));
    ASSERT_TRUE(triggered.isSupported()) << triggered.unsupported.join(",").toStdString();
    EXPECT_EQ(triggered.paymentLink().param(QStringLiteral("Defined")), QStringLiteral("TriggeredPlayer"));
    const UnlessSpec target = specOf(QStringLiteral("Draw<1/Player.TriggeredTarget>"), "",
                                     QStringLiteral("DB$ Draw | UnlessPayer$ TriggeredTarget"));
    ASSERT_TRUE(target.isSupported()) << target.unsupported.join(",").toStdString();
    EXPECT_EQ(target.paymentLink().param(QStringLiteral("Defined")), QStringLiteral("TriggeredTarget"));

    // The server checks the payer's library, so the named player must be the payer.
    EXPECT_FALSE(specOf(QStringLiteral("Draw<1/Player.TriggeredPlayer>")).isSupported());
    // `Player.targetedBy` is a player form no reader knows.
    EXPECT_FALSE(specOf(QStringLiteral("Draw<4/Player.targetedBy>")).isSupported());
    // A counted Draw amount is worked out when planned.
    EXPECT_TRUE(specOf(QStringLiteral("Draw<X/You>"), "SVar:X:Count$Valid Artifact.YouCtrl\n").isSupported());
}

TEST(T5CostUnless, PutCardToLibraryFromHand)
{
    const UnlessSpec hand = specOf(QStringLiteral("PutCardToLibFromHand<1/0/Card>"));
    ASSERT_TRUE(hand.isSupported()) << hand.unsupported.join(",").toStdString();
    const ScriptAbility pay = hand.paymentLink();
    EXPECT_EQ(pay.api, QStringLiteral("ChangeZone"));
    EXPECT_EQ(pay.param(QStringLiteral("Origin")), QStringLiteral("Hand"));
    EXPECT_EQ(pay.param(QStringLiteral("Destination")), QStringLiteral("Library"));
    EXPECT_EQ(pay.param(QStringLiteral("LibraryPosition")), QStringLiteral("0"));
    EXPECT_EQ(pay.param(QStringLiteral("ChangeType")), QStringLiteral("Card"));
    EXPECT_EQ(pay.param(QStringLiteral("ChangeNum")), QStringLiteral("1"));
    EXPECT_EQ(pay.param(QStringLiteral("DefinedPlayer")), QStringLiteral("You"));
    // Tainted Specter: the targeted player puts a card from their hand on top of their library.
    const UnlessSpec targeted =
        specOf(QStringLiteral("PutCardToLibFromHand<1/0/Card>"), "",
               QStringLiteral("DB$ Discard | Defined$ TargetedController | UnlessPayer$ TargetedController"));
    ASSERT_TRUE(targeted.isSupported()) << targeted.unsupported.join(",").toStdString();
    EXPECT_EQ(targeted.paymentLink().param(QStringLiteral("DefinedPlayer")), QStringLiteral("TargetedController"));
    // PutCardToLibFromSameGrave sends each card to its owner's library, which one payer's link cannot do.
    EXPECT_FALSE(specOf(QStringLiteral("PutCardToLibFromSameGrave<2/-1/Card>")).isSupported());
}

TEST(T5CostUnless, SVarAmountsArePaidWhenCountExprReadsThem)
{
    const char *counted = "SVar:X:Count$Valid Creature.YouCtrl\nSVar:Y:Count$Valid Land.YouCtrl\n";
    const UnlessSpec life = specOf(QStringLiteral("PayLife<X>"), counted);
    ASSERT_TRUE(life.isSupported()) << life.unsupported.join(",").toStdString();
    EXPECT_EQ(life.partText(), QStringLiteral("X life"));
    EXPECT_EQ(specOf(QStringLiteral("PayLife<Y>"), counted).partText(), QStringLiteral("Y life"));
    EXPECT_TRUE(specOf(QStringLiteral("Sac<X/Permanent>"), counted).isSupported());
    EXPECT_TRUE(specOf(QStringLiteral("Discard<Y/Card>"), counted).isSupported());
    // An amount no CountExpr can read stays manual with the reason it names.
    EXPECT_FALSE(specOf(QStringLiteral("Z"), "SVar:Z:Count$NoSuchThing\n").isSupported());
    const UnlessSpec chosen = specOf(QStringLiteral("Y"), "SVar:Y:Count$ChosenSize\n");
    EXPECT_FALSE(chosen.isSupported());
    EXPECT_TRUE(chosen.unsupported.first().startsWith(QStringLiteral("unless:cost:Y:")))
        << chosen.unsupported.join(",").toStdString();
}

TEST(T5CostUnless, ShapesThatNeedAnotherSeamStayManual)
{
    // Each keeps its own reason instead of running free; they need a payment the unless path does not plan yet.
    const QList<QPair<QString, QString>> refused = {
        {QStringLiteral("DefinedCost_Self"), QStringLiteral("unless:cost:DefinedCost_Self")},
        {QStringLiteral("DefinedCost_Remembered_Minus2"), QStringLiteral("unless:cost:DefinedCost_Remembered_Minus2")},
        {QStringLiteral("DefinedCost_ChosenCard"), QStringLiteral("unless:cost:DefinedCost_ChosenCard")},
        {QStringLiteral("DefinedSACost_TriggeredSpellAbility"),
         QStringLiteral("unless:cost:DefinedSACost_TriggeredSpellAbility")},
        {QStringLiteral("AddMana<1/R>"), QStringLiteral("unless:cost:AddMana<1/R>")},
        {QStringLiteral("Behold<1/Elf>"), QStringLiteral("unless:cost:Behold<1/Elf>")},
        {QStringLiteral("CollectEvidence<9>"), QStringLiteral("unless:cost:CollectEvidence<9>")},
        {QStringLiteral("Waterbend<2>"), QStringLiteral("unless:cost:Waterbend<2>")},
        {QStringLiteral("ExileFromTop<1/Card>"), QStringLiteral("unless:cost:ExileFromTop<1/Card>")},
        {QStringLiteral("FlipCoin<1>"), QStringLiteral("unless:cost:FlipCoin<1>")},
        {QStringLiteral("LifeTotalHalfUp"), QStringLiteral("unless:cost:LifeTotalHalfUp")},
        {QStringLiteral("GainLife<1/Player.Opponent>"), QStringLiteral("unless:cost:GainLife<1/Player.Opponent>")},
        {QStringLiteral("RemoveAnyCounter<1/Any/Permanent>"),
         QStringLiteral("unless:cost:RemoveAnyCounter<1/Any/Permanent>")},
        {QStringLiteral("Mandatory ExileFromGrave<2/Card>"),
         QStringLiteral("unless:cost:Mandatory ExileFromGrave<2/Card>")},
    };
    for (const auto &each : refused) {
        const UnlessSpec spec = specOf(each.first);
        EXPECT_FALSE(spec.isSupported()) << each.first.toStdString();
        EXPECT_TRUE(spec.unsupported.contains(each.second))
            << each.first.toStdString() << " -> " << spec.unsupported.join(",").toStdString();
    }
}

TEST(T5CostUnless, FaceSupportReportsTheSameShapes)
{
    EXPECT_TRUE(faceReasons(QStringLiteral("SP$ Draw | UnlessCost$ Draw<1/Player.Activator>")).isEmpty());
    EXPECT_TRUE(faceReasons(QStringLiteral("SP$ Draw | UnlessCost$ 1 PayLife<1>")).isEmpty());
    EXPECT_TRUE(faceReasons(QStringLiteral("SP$ Draw | UnlessCost$ PutCardToLibFromHand<1/0/Card>")).isEmpty());
    EXPECT_TRUE(faceReasons(QStringLiteral("SP$ Draw | UnlessCost$ Behold<1/Elf>"))
                    .contains(QStringLiteral("unless:cost:Behold<1/Elf>")));
}
