// t8-321 cost parts: unless cost (part 5): a cost written as another card's mana cost (the chosen card, the
// remembered card less {2}, the triggering spell) and Kuroki's "target opponent may draw four cards". Scripts are
// made-up links in Forge syntax shaped like Flash, Tariff, Ice Cave and Kuroki, Thief of Talents.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/unless_spec.h>

using namespace rules;

namespace
{
UnlessSpec specOf(const QString &link, const QMap<QString, QString> &svars = {})
{
    return UnlessSpec::parse(ScriptAbility::parse(link), &svars);
}
} // namespace

TEST(T8321CostPartsUnlessCostP5, DefinedCostWordsNameTheirCard)
{
    ASSERT_TRUE(definedCostSource(QStringLiteral("DefinedCost_Self")).has_value());
    EXPECT_EQ(definedCostSource(QStringLiteral("DefinedCost_Self"))->defined, QStringLiteral("Self"));
    const auto minus = definedCostSource(QStringLiteral("DefinedCost_Remembered_Minus2"));
    ASSERT_TRUE(minus.has_value());
    EXPECT_EQ(minus->defined, QStringLiteral("Remembered"));
    EXPECT_EQ(minus->reduce, 2);
    EXPECT_EQ(definedCostSource(QStringLiteral("DefinedCost_ChosenCard"))->defined, QStringLiteral("ChosenCard"));
    EXPECT_EQ(definedCostSource(QStringLiteral("DefinedSACost_TriggeredSpellAbility"))->defined,
              QStringLiteral("TriggeredSpellAbility"));
    EXPECT_FALSE(definedCostSource(QStringLiteral("DefinedCost_Nonsense")).has_value());
    EXPECT_FALSE(definedCostSource(QStringLiteral("PayLife")).has_value());
}

TEST(T8321CostPartsUnlessCostP5, RememberedCardLessTwoIsOnePricedPart)
{
    // Flash: "sacrifice it unless you pay its mana cost reduced by {2}".
    const UnlessSpec spec =
        specOf(QStringLiteral("DB$ SacrificeAll | Defined$ Remembered | UnlessCost$ DefinedCost_Remembered_Minus2 | "
                              "UnlessPayer$ You"));
    ASSERT_TRUE(spec.isSupported()) << spec.unsupported.join(",").toStdString();
    ASSERT_TRUE(spec.hasPart);
    EXPECT_EQ(spec.part.kind, QStringLiteral("DefinedCost_Remembered_Minus2"));
    EXPECT_TRUE(spec.paymentLinks().isEmpty()); // paid from the mana pool
    EXPECT_TRUE(spec.partText().contains(QStringLiteral("reduced by {2}"))) << spec.partText().toStdString();
}

TEST(T8321CostPartsUnlessCostP5, ChosenCardCostIsOnePricedPart)
{
    // Tariff: "unless they pay that creature's mana cost" (the card an earlier ChooseCard picked).
    const UnlessSpec spec = specOf(QStringLiteral(
        "DB$ Sacrifice | Defined$ You | SacValid$ Card.ChosenCard | UnlessCost$ DefinedCost_ChosenCard | "
        "UnlessPayer$ You"));
    ASSERT_TRUE(spec.isSupported()) << spec.unsupported.join(",").toStdString();
    EXPECT_EQ(spec.part.kind, QStringLiteral("DefinedCost_ChosenCard"));
    EXPECT_TRUE(spec.paymentLinks().isEmpty());
}

TEST(T8321CostPartsUnlessCostP5, TriggeringSpellCostIsOnePricedPart)
{
    // Ice Cave: any other player may pay the cast spell's mana cost; if they do, the spell is countered.
    const UnlessSpec spec =
        specOf(QStringLiteral("DB$ Counter | Defined$ TriggeredSpellAbility | "
                              "UnlessCost$ DefinedSACost_TriggeredSpellAbility | UnlessPayer$ TriggeredActivator | "
                              "UnlessSwitched$ True"));
    ASSERT_TRUE(spec.isSupported()) << spec.unsupported.join(",").toStdString();
    EXPECT_EQ(spec.part.kind, QStringLiteral("DefinedSACost_TriggeredSpellAbility"));
    EXPECT_TRUE(spec.switched);
}

TEST(T8321CostPartsUnlessCostP5, UnknownDefinedWordStaysManual)
{
    const UnlessSpec spec = specOf(QStringLiteral("DB$ Draw | UnlessCost$ DefinedCost_Nonsense | UnlessPayer$ You"));
    EXPECT_FALSE(spec.isSupported());
    EXPECT_TRUE(spec.unsupported.contains(QStringLiteral("unless:cost:DefinedCost_Nonsense")))
        << spec.unsupported.join(",").toStdString();
}

TEST(T8321CostPartsUnlessCostP5, TargetedPlayerDrawsFourIsSupported)
{
    // Kuroki, Thief of Talents: the targeted opponent may draw four cards.
    const UnlessSpec spec =
        specOf(QStringLiteral("DB$ RevealHand | ValidTgts$ Opponent | UnlessCost$ Draw<4/Player.targetedBy> | "
                              "UnlessPayer$ Player.targetedBy | UnlessSwitched$ True"));
    ASSERT_TRUE(spec.isSupported()) << spec.unsupported.join(",").toStdString();
    EXPECT_EQ(spec.part.kind, QStringLiteral("Draw"));
    EXPECT_EQ(spec.part.amount, 4);
    EXPECT_EQ(spec.payer, UnlessSpec::Payer::Targeted);
}

TEST(T8321CostPartsUnlessCostP5, CostPricedFromAnEarlierLinksCardIsPlannedLate)
{
    // The chosen / remembered card exists only after the earlier links are planned, so these are planned late; the
    // triggering spell and the source are known up front.
    EXPECT_TRUE(
        specOf(QStringLiteral("DB$ Sacrifice | Defined$ Remembered | UnlessCost$ DefinedCost_Remembered_Minus2 | "
                              "UnlessPayer$ You"))
            .pricesEarlierCard);
    EXPECT_TRUE(specOf(QStringLiteral("DB$ Sacrifice | Defined$ You | SacValid$ Card.ChosenCard | "
                                      "UnlessCost$ DefinedCost_ChosenCard | UnlessPayer$ You"))
                    .pricesEarlierCard);
    EXPECT_FALSE(specOf(QStringLiteral("DB$ Counter | Defined$ TriggeredSpellAbility | "
                                       "UnlessCost$ DefinedSACost_TriggeredSpellAbility | "
                                       "UnlessPayer$ TriggeredActivator | UnlessSwitched$ True"))
                     .pricesEarlierCard);
    EXPECT_FALSE(
        specOf(QStringLiteral("DB$ Sacrifice | UnlessCost$ DefinedCost_Self | UnlessPayer$ You")).pricesEarlierCard);
}

TEST(T8321CostPartsUnlessCostP5, FlashShapedChainIsSupported)
{
    const QString text = QStringLiteral(
        "Name:Test Flash\nManaCost:U\nTypes:Sorcery\n"
        "A:SP$ ChangeZone | Origin$ Hand | Destination$ Battlefield | ChangeType$ Creature | ChangeNum$ 1 | Hidden$ "
        "True | Mandatory$ True | RememberChanged$ True | "
        "SubAbility$ DBSac\n"
        "SVar:DBSac:DB$ SacrificeAll | Defined$ Remembered | UnlessCost$ DefinedCost_Remembered_Minus2 | "
        "UnlessPayer$ You | SubAbility$ DBCleanup\n"
        "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n");
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_TRUE(s.abilities[0].supported) << s.abilities[0].reasons.join(QLatin1Char(',')).toStdString();
}
