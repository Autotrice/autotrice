// t8-077: player-valued UnlessPayer forms read through PlayerSpec (the triggered card's controller, the triggering
// spell ability's controller, a remembered card's controller, the link's targeted player), and a per-counter unless
// cost repeats every part whose payment reads its amount.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/player_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/unless_spec.h>

using namespace rules;

namespace
{
FaceSupport check(const char *ability, const char *types = "Sorcery")
{
    const QString body = QString::fromLatin1(ability);
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:%1\n%2%3\n")
                             .arg(QString::fromLatin1(types),
                                  body.startsWith(QLatin1String("T:")) ? QString() : QStringLiteral("A:"), body);
    return checkSupport(CardScript::parse(text).faces[0]);
}

bool supported(const char *ability, const char *types = "Sorcery")
{
    const FaceSupport s = check(ability, types);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}

UnlessSpec parse(const char *link)
{
    return UnlessSpec::parse(ScriptAbility::parse(QString::fromLatin1(link)));
}
} // namespace

TEST(T8077ActingPlayerReaderPayer, TriggeredCardLkiControllerIsTheTriggeredCardsController)
{
    // Charismatic Conqueror: "they may tap that permanent" - the payer is the controller of the card that triggered.
    EXPECT_EQ(PlayerSpec::parse(QStringLiteral("TriggeredCardLKIController")).kind,
              PlayerSpec::Kind::TriggeredCardController);
    const UnlessSpec spec = parse("DB$ Token | UnlessCost$ 1 | UnlessPayer$ TriggeredCardLKIController");
    EXPECT_TRUE(spec.isSupported()) << spec.unsupported.join(",").toStdString();
    EXPECT_EQ(spec.payer, UnlessSpec::Payer::Defined);
    EXPECT_EQ(spec.payerText, QStringLiteral("TriggeredCardLKIController"));
    EXPECT_TRUE(
        supported("T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature.OppCtrl | "
                  "Execute$ TrigToken | TriggerZones$ Battlefield\n"
                  "SVar:TrigToken:DB$ Token | TokenScript$ w_1_1_vampire | UnlessCost$ 1 | "
                  "UnlessPayer$ TriggeredCardLKIController",
                  "Creature"));
}

TEST(T8077ActingPlayerReaderPayer, TriggeredSpellAbilityControllerIsTheTriggeredSourcesController)
{
    // Strict Proctor: "counter that ability unless its controller pays" - the payer is the controller of the
    // triggering spell ability, which the trigger records as its source's controller.
    EXPECT_EQ(PlayerSpec::parse(QStringLiteral("TriggeredSpellAbilityController")).kind,
              PlayerSpec::Kind::TriggeredSourceController);
    const UnlessSpec spec = parse("DB$ Draw | UnlessCost$ 2 | UnlessPayer$ TriggeredSpellAbilityController");
    EXPECT_TRUE(spec.isSupported()) << spec.unsupported.join(",").toStdString();
    EXPECT_EQ(spec.payer, UnlessSpec::Payer::Defined);
    // A BecomesTarget trigger records the targeting spell ability's controller.
    EXPECT_TRUE(supported("T:Mode$ BecomesTarget | ValidTarget$ Creature | Execute$ TrigCounter | "
                          "TriggerZones$ Battlefield\n"
                          "SVar:TrigCounter:DB$ Draw | UnlessCost$ 2 | UnlessPayer$ TriggeredSpellAbilityController",
                          "Creature"));
}

TEST(T8077ActingPlayerReaderPayer, RememberedControllerAndNonTriggeredCardControllerAreDefinedPayers)
{
    for (const char *payer : {"RememberedController", "NonTriggeredCardController"}) {
        const UnlessSpec spec = parse((std::string("DB$ Draw | UnlessCost$ 1 | UnlessPayer$ ") + payer).c_str());
        EXPECT_TRUE(spec.isSupported()) << payer << ": " << spec.unsupported.join(",").toStdString();
        EXPECT_EQ(spec.payer, UnlessSpec::Payer::Defined) << payer;
    }
}

TEST(T8077ActingPlayerReaderPayer, PlayerTargetedByIsTheLinksTargetedPlayer)
{
    // Kuroki, Thief of Talents: the targeted opponent may draw four cards instead.
    EXPECT_EQ(PlayerSpec::parse(QStringLiteral("Player.targetedBy")).kind, PlayerSpec::Kind::TargetedPlayer);
    const UnlessSpec spec = parse("DB$ RevealHand | ValidTgts$ Opponent | UnlessCost$ Draw<4/Player.targetedBy> | "
                                  "UnlessPayer$ Player.targetedBy | UnlessSwitched$ True");
    EXPECT_TRUE(spec.isSupported()) << spec.unsupported.join(",").toStdString();
    EXPECT_EQ(spec.payer, UnlessSpec::Payer::Targeted);
    // With no target of its own the link has nobody to name.
    EXPECT_FALSE(supported("SP$ Draw | UnlessCost$ 2 | UnlessPayer$ Player.targetedBy"));
    EXPECT_TRUE(supported("SP$ DealDamage | ValidTgts$ Any | NumDmg$ 1 | UnlessCost$ 2 | "
                          "UnlessPayer$ Player.targetedBy"));
}

TEST(T8077ActingPlayerReaderPayer, TapTypeCostIsPaidByTheDefinedPayer)
{
    // Charismatic Conqueror: the opponent who controls the triggering permanent may tap it. The Tap link names
    // that payer, and the handler asks them (not the caster) to pick.
    const UnlessSpec spec = parse("DB$ Token | UnlessCost$ tapXType<1/Card.TriggeredCard/that card> | "
                                  "UnlessPayer$ TriggeredCardLKIController");
    EXPECT_TRUE(spec.isSupported()) << spec.unsupported.join(",").toStdString();
    EXPECT_EQ(spec.payer, UnlessSpec::Payer::Defined);
    const ScriptAbility pay = spec.paymentLink();
    EXPECT_EQ(pay.api, QStringLiteral("Tap"));
    EXPECT_EQ(pay.param(QStringLiteral("Defined")), QStringLiteral("TriggeredCardLKIController"));
    EXPECT_EQ(pay.param(QStringLiteral("CardChoices")), QStringLiteral("Card.TriggeredCard.YouCtrl"));
    // At payment time the payer is the one the unless question named.
    EXPECT_EQ(spec.paymentLinks(5).first().param(QStringLiteral("Defined")),
              QStringLiteral("RepeatEachPlayer:5"));
    EXPECT_TRUE(supported("T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | "
                          "ValidCard$ Creature.OppCtrl+untapped | Execute$ TrigToken | TriggerZones$ Battlefield\n"
                          "SVar:TrigToken:DB$ Token | TokenScript$ w_1_1_vampire | "
                          "UnlessCost$ tapXType<1/Card.TriggeredCard/that card> | "
                          "UnlessPayer$ TriggeredCardLKIController",
                          "Creature"));
}

TEST(T8077ActingPlayerReaderPayer, PerCounterRepeatsEveryPartWhosePaymentReadsItsAmount)
{
    // A cumulative upkeep cost is owed once per age counter. The server multiplies the part's amount and the mana,
    // so every part whose payment link reads the amount can repeat.
    for (const char *cost :
         {"PayLife<1>", "B PayLife<1>", "Sac<1/Creature>", "Sac<1/Land>", "Draw<1/You>", "Discard<1/Card>",
          "AddCounter<1/M1M1>", "AddCounter<1/P1P1/Creature.OppCtrl/a creature an opponent controls>", "Mill<1>",
          "PutCardToLibFromSameGrave<2/-1/Card>", "AddMana<1/R>"}) {
        const UnlessSpec spec = UnlessSpec::parse(
            ScriptAbility::parse(QStringLiteral("DB$ Sacrifice | Defined$ Self | UnlessCost$ %1 | UnlessPayer$ You | "
                                                "UnlessPerCounter$ AGE")
                                     .arg(QString::fromLatin1(cost))));
        EXPECT_TRUE(spec.isSupported()) << cost << ": " << spec.unsupported.join(",").toStdString();
        EXPECT_EQ(spec.perCounter, QStringLiteral("AGE")) << cost;
    }
}

TEST(T8077ActingPlayerReaderPayer, PerCounterRefusesShapesThatCannotRepeat)
{
    // Half a life total is not linear, the source is one card, and one counter of any type is a fixed one.
    for (const char *cost : {"LifeTotalHalfUp", "Sac<1/CARDNAME>", "RemoveAnyCounter<1/Any/Permanent>",
                             "ExileAnyGrave<1/Card.TriggeredCard>"}) {
        const UnlessSpec spec = UnlessSpec::parse(
            ScriptAbility::parse(QStringLiteral("DB$ Sacrifice | Defined$ Self | UnlessCost$ %1 | UnlessPayer$ You | "
                                                "UnlessPerCounter$ AGE")
                                     .arg(QString::fromLatin1(cost))));
        EXPECT_FALSE(spec.isSupported()) << cost;
        EXPECT_TRUE(spec.unsupported.contains(QStringLiteral("unless:per-counter"))) << cost;
    }
    // Only the permanent's controller pays its upkeep.
    EXPECT_FALSE(
        UnlessSpec::parse(ScriptAbility::parse(
                              "DB$ Sacrifice | Defined$ Self | UnlessCost$ PayLife<1> | UnlessPayer$ TriggeredPlayer | "
                              "UnlessPerCounter$ AGE"))
            .isSupported());
}
