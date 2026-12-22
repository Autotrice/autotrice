// t8-317 cost parts: unless cost (part 1): the unless-cost part reader pays RemoveAnyCounter from any permanent,
// a Mandatory single part, PutCardToLibFromSameGrave, LifeTotalHalfUp and GainLife for an opponent.
// Scripts are made-up cards in Forge syntax, shaped like the real ones (Chisei, Egon, Jotun Grunt, Temporal
// Extortion, Wall of Shards).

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

QStringList linksText(const UnlessSpec &spec, int payerId = -1)
{
    QStringList texts;
    for (const ScriptAbility &link : spec.paymentLinks(payerId)) {
        texts.append(link.api);
    }
    return texts;
}
} // namespace

TEST(T8317CostPartsUnlessCostP1, MandatorySinglePartIsPayable)
{
    // Egon, God of Death: `Mandatory ExileFromGrave<2/Card>` is the same exile-two-cards part, paid without a
    // question when the payer can. The Mandatory word is not a reason by itself.
    const UnlessSpec spec = specOf(QStringLiteral("Mandatory ExileFromGrave<2/Card>"),
                                   "", QStringLiteral("DB$ Sacrifice | UnlessPayer$ You"));
    ASSERT_TRUE(spec.isSupported()) << spec.unsupported.join(",").toStdString();
    EXPECT_TRUE(spec.hasPart);
    EXPECT_EQ(spec.part.kind, QStringLiteral("ExileFromGrave"));
    EXPECT_EQ(spec.part.amount, 2);
    EXPECT_TRUE(spec.mandatory);
    const ScriptAbility pay = spec.paymentLink();
    EXPECT_EQ(pay.api, QStringLiteral("ChangeZone"));
    EXPECT_EQ(pay.param(QStringLiteral("Origin")), QStringLiteral("Graveyard"));
    EXPECT_EQ(pay.param(QStringLiteral("Destination")), QStringLiteral("Exile"));
    EXPECT_EQ(pay.param(QStringLiteral("ChangeNum")), QStringLiteral("2"));
    EXPECT_EQ(pay.param(QStringLiteral("DefinedPlayer")), QStringLiteral("You"));
    // Mandatory beside mana is still several pieces: it stays manual.
    EXPECT_FALSE(specOf(QStringLiteral("1 Mandatory ExileFromGrave<2/Card>")).isSupported());
}

TEST(T8317CostPartsUnlessCostP1, RemoveAnyCounterFromPermanent)
{
    // Chisei, Heart of Oceans and Hungry Hungry Heifer: remove a counter from a permanent you control. The payer
    // picks one that has a counter, then the chosen permanent loses one of any type.
    const UnlessSpec spec = specOf(QStringLiteral("RemoveAnyCounter<1/Any/Permanent>"),
                                   "", QStringLiteral("DB$ Sacrifice | UnlessPayer$ You"));
    ASSERT_TRUE(spec.isSupported()) << spec.unsupported.join(",").toStdString();
    EXPECT_EQ(spec.part.kind, QStringLiteral("RemoveAnyCounter"));
    const QList<ScriptAbility> links = spec.paymentLinks();
    ASSERT_EQ(links.size(), 2);
    EXPECT_EQ(links[0].api, QStringLiteral("ChooseCard"));
    EXPECT_EQ(links[0].param(QStringLiteral("Defined")), QStringLiteral("You"));
    EXPECT_EQ(links[0].param(QStringLiteral("Choices")), QStringLiteral("Permanent.YouCtrl+HasCounters"));
    EXPECT_EQ(links[0].param(QStringLiteral("RememberChosen")), QStringLiteral("True"));
    EXPECT_EQ(links[1].api, QStringLiteral("RemoveCounter"));
    EXPECT_EQ(links[1].param(QStringLiteral("Defined")), QStringLiteral("Remembered"));
    EXPECT_EQ(links[1].param(QStringLiteral("CounterType")), QStringLiteral("Any"));
    EXPECT_EQ(links[1].param(QStringLiteral("CounterNum")), QStringLiteral("1"));
    // The source-only form keeps its own link.
    const UnlessSpec self = specOf(QStringLiteral("RemoveAnyCounter<1/Any/CARDNAME>"),
                                   "", QStringLiteral("DB$ Sacrifice | UnlessPayer$ You"));
    ASSERT_TRUE(self.isSupported()) << self.unsupported.join(",").toStdString();
    ASSERT_FALSE(self.paymentLinks().isEmpty());
    EXPECT_EQ(self.paymentLinks().first().param(QStringLiteral("Defined")), QStringLiteral("Self"));
    // A different permanent type or a larger amount is not read yet.
    EXPECT_FALSE(specOf(QStringLiteral("RemoveAnyCounter<3/QUEST/Permanent/permanents>")).isSupported());
}

TEST(T8317CostPartsUnlessCostP1, PutCardsFromOneGraveyardOnTheLibrary)
{
    // Jotun Grunt: `PutCardToLibFromSameGrave<2/-1/Card>` puts two cards from a single graveyard on the bottom of
    // their owner's library. The payer picks the graveyard, then the cards from it.
    const UnlessSpec spec = specOf(QStringLiteral("PutCardToLibFromSameGrave<2/-1/Card>"),
                                   "", QStringLiteral("DB$ Sacrifice | UnlessPayer$ You"));
    ASSERT_TRUE(spec.isSupported()) << spec.unsupported.join(",").toStdString();
    EXPECT_EQ(spec.part.kind, QStringLiteral("PutCardToLibFromSameGrave"));
    const QList<ScriptAbility> links = spec.paymentLinks();
    ASSERT_EQ(links.size(), 2);
    EXPECT_EQ(links[0].api, QStringLiteral("ChoosePlayer"));
    EXPECT_EQ(links[0].param(QStringLiteral("Choices")), QStringLiteral("Player"));
    EXPECT_EQ(links[1].api, QStringLiteral("ChangeZone"));
    EXPECT_EQ(links[1].param(QStringLiteral("Origin")), QStringLiteral("Graveyard"));
    EXPECT_EQ(links[1].param(QStringLiteral("Destination")), QStringLiteral("Library"));
    EXPECT_EQ(links[1].param(QStringLiteral("LibraryPosition")), QStringLiteral("-1"));
    EXPECT_EQ(links[1].param(QStringLiteral("ChangeType")), QStringLiteral("Card"));
    EXPECT_EQ(links[1].param(QStringLiteral("ChangeNum")), QStringLiteral("2"));
    EXPECT_EQ(links[1].param(QStringLiteral("DefinedPlayer")), QStringLiteral("ChosenPlayer"));
}

TEST(T8317CostPartsUnlessCostP1, LifeTotalHalfUp)
{
    // Temporal Extortion: any player may pay half their life, rounded up. The number is their life total's, worked
    // out when they are asked, so the parsed part carries no amount.
    const UnlessSpec spec = specOf(QStringLiteral("LifeTotalHalfUp"), "",
                                   QStringLiteral("DB$ Counter | UnlessPayer$ Player | UnlessSwitched$ True"));
    ASSERT_TRUE(spec.isSupported()) << spec.unsupported.join(",").toStdString();
    EXPECT_EQ(spec.payer, UnlessSpec::Payer::Any);
    EXPECT_TRUE(spec.switched);
    EXPECT_TRUE(spec.hasPart);
    EXPECT_EQ(spec.part.kind, QStringLiteral("LifeTotalHalfUp"));
    EXPECT_TRUE(spec.partText().contains(QStringLiteral("half your life")));
    const ScriptAbility pay = spec.paymentLink();
    EXPECT_EQ(pay.api, QStringLiteral("LoseLife"));
    EXPECT_EQ(pay.param(QStringLiteral("Defined")), QStringLiteral("Player"));
    // When a player of the any-player loop pays, the link names that one player.
    const QList<ScriptAbility> links = spec.paymentLinks(5);
    ASSERT_FALSE(links.isEmpty());
    EXPECT_EQ(links.first().param(QStringLiteral("Defined")), QStringLiteral("RepeatEachPlayer:5"));
}

TEST(T8317CostPartsUnlessCostP1, GainLifeForAnOpponent)
{
    // Wall of Shards: an opponent gains 1 life. The payer picks one opponent, who gains it.
    const UnlessSpec spec = specOf(QStringLiteral("GainLife<1/Player.Opponent>"),
                                   "", QStringLiteral("DB$ Sacrifice | UnlessPayer$ You"));
    ASSERT_TRUE(spec.isSupported()) << spec.unsupported.join(",").toStdString();
    EXPECT_EQ(spec.part.kind, QStringLiteral("GainLife"));
    const QList<ScriptAbility> links = spec.paymentLinks();
    ASSERT_EQ(links.size(), 2);
    EXPECT_EQ(links[0].api, QStringLiteral("ChoosePlayer"));
    EXPECT_EQ(links[0].param(QStringLiteral("Choices")), QStringLiteral("Opponent"));
    EXPECT_EQ(links[1].api, QStringLiteral("GainLife"));
    EXPECT_EQ(links[1].param(QStringLiteral("Defined")), QStringLiteral("ChosenPlayer"));
    EXPECT_EQ(links[1].param(QStringLiteral("LifeAmount")), QStringLiteral("1"));
}

TEST(T8317CostPartsUnlessCostP1, PickerPartsNeedTheCasterAsPayer)
{
    // The payment's ChooseCard / ChoosePlayer prompt goes to the link's controller, so a payer who is not the
    // caster keeps these forms manual instead of asking the wrong player.
    EXPECT_FALSE(specOf(QStringLiteral("GainLife<1/Player.Opponent>"),
                        "", QStringLiteral("DB$ Draw | UnlessPayer$ TriggeredPlayer"))
                     .isSupported());
    EXPECT_FALSE(specOf(QStringLiteral("RemoveAnyCounter<1/Any/Permanent>"),
                        "", QStringLiteral("DB$ Draw | UnlessPayer$ TriggeredPlayer"))
                     .isSupported());
    EXPECT_FALSE(specOf(QStringLiteral("PutCardToLibFromSameGrave<2/-1/Card>"),
                        "", QStringLiteral("DB$ Draw | UnlessPayer$ TriggeredPlayer"))
                     .isSupported());
}

TEST(T8317CostPartsUnlessCostP1, CumulativeUpkeepScalesThePart)
{
    // A cumulative upkeep cost is paid once per age counter; these parts scale their amount like a life cost.
    const UnlessSpec grunt = specOf(QStringLiteral("PutCardToLibFromSameGrave<2/-1/Card>"), "",
                                    QStringLiteral("DB$ Sacrifice | UnlessPayer$ You | UnlessPerCounter$ AGE"));
    EXPECT_TRUE(grunt.isSupported()) << grunt.unsupported.join(",").toStdString();
    EXPECT_EQ(grunt.perCounter, QStringLiteral("AGE"));
    const UnlessSpec shards = specOf(QStringLiteral("GainLife<1/Player.Opponent>"), "",
                                     QStringLiteral("DB$ Sacrifice | UnlessPayer$ You | UnlessPerCounter$ AGE"));
    EXPECT_TRUE(shards.isSupported()) << shards.unsupported.join(",").toStdString();
}
