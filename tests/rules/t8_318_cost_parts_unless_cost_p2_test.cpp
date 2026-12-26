// t8-318 cost parts: unless cost (part 2): a cost written as the card's own mana cost (DefinedCost_Self), an
// AddMana upkeep cost, Behold, and an AddCounter on a permanent the trigger's player picks. Scripts are made-up
// cards in Forge syntax, shaped like the real ones (Disruption Aura, Braid of Fire, Elven Passage, Thelon's Chant).

#include <gtest/gtest.h>
#include <libcockatrice/rules/ability_grant.h>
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

CardFace faceOf(const char *text)
{
    return CardScript::parse(QString::fromLatin1(text)).faces[0];
}
} // namespace

TEST(T8318CostPartsUnlessCostP2, DefinedCostSelfIsPaidFromTheSource)
{
    // Disruption Aura, Essence Leak, Pendrell Flux: "sacrifice this permanent unless you pay its mana cost". The
    // number is the source permanent's own mana cost, known only when the cost is planned, so the parsed part
    // carries none.
    const UnlessSpec spec =
        specOf(QStringLiteral("DefinedCost_Self"), "", QStringLiteral("DB$ Sacrifice | UnlessPayer$ You"));
    ASSERT_TRUE(spec.isSupported()) << spec.unsupported.join(",").toStdString();
    ASSERT_TRUE(spec.hasPart);
    EXPECT_EQ(spec.part.kind, QStringLiteral("DefinedCost_Self"));
    EXPECT_TRUE(spec.paymentLinks().isEmpty()); // the mana is paid from the pool: no effect link
    EXPECT_TRUE(spec.partText().contains(QStringLiteral("mana cost")));
}

TEST(T8318CostPartsUnlessCostP2, DefinedCostSelfGrantedTriggerIsSupported)
{
    // The real shape: an Aura grants the trigger and its Execute$ line to the permanent it enchants.
    const CardFace face =
        faceOf("Name:Test Aura\nManaCost:2 U\nTypes:Enchantment Aura\n"
               "S:Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Artifact | AddTrigger$ TrigPhase | "
               "AddSVar$ TrigPay | Description$ x\n"
               "SVar:TrigPhase:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | Execute$ TrigPay | "
               "TriggerZones$ Battlefield | TriggerDescription$ x\n"
               "SVar:TrigPay:DB$ Sacrifice | UnlessCost$ DefinedCost_Self | UnlessPayer$ You\n");
    const AbilityGrant grant = AbilityGrant::parse(face.statics.value(0), face);
    EXPECT_TRUE(grant.supported()) << grant.unsupported.join(",").toStdString();
    EXPECT_FALSE(grant.unsupported.join(QLatin1Char(',')).contains(QStringLiteral("unless:cost:")));
}

TEST(T8318CostPartsUnlessCostP2, AddManaIsPaidByAddingIt)
{
    // Braid of Fire: cumulative upkeep "Add {R}". The payment adds the mana to the payer's pool; per age counter
    // it is added once more, like a life cost.
    const UnlessSpec spec =
        specOf(QStringLiteral("AddMana<1/R>"), "",
               QStringLiteral("DB$ Sacrifice | Defined$ Self | UnlessPayer$ You | UnlessPerCounter$ AGE"));
    ASSERT_TRUE(spec.isSupported()) << spec.unsupported.join(",").toStdString();
    EXPECT_EQ(spec.perCounter, QStringLiteral("AGE"));
    ASSERT_TRUE(spec.hasPart);
    EXPECT_EQ(spec.part.kind, QStringLiteral("AddMana"));
    const ScriptAbility pay = spec.paymentLink();
    EXPECT_EQ(pay.api, QStringLiteral("Mana"));
    EXPECT_EQ(pay.param(QStringLiteral("Produced")), QStringLiteral("R"));
    EXPECT_EQ(pay.param(QStringLiteral("Amount")), QStringLiteral("1"));
}

TEST(T8318CostPartsUnlessCostP2, BeholdChoosesAHandCardOrAControlledPermanent)
{
    // Elven Passage: "You may behold an Elf. If you do, untap that land." One choice from the hand or the
    // battlefield, so the payment is a ChooseCard over both zones.
    const UnlessSpec spec = specOf(QStringLiteral("Behold<1/Elf>"), "",
                                   QStringLiteral("DB$ Untap | Defined$ Remembered | UnlessPayer$ You | "
                                                  "UnlessSwitched$ True"));
    ASSERT_TRUE(spec.isSupported()) << spec.unsupported.join(",").toStdString();
    EXPECT_TRUE(spec.switched);
    const QList<ScriptAbility> links = spec.paymentLinks();
    ASSERT_EQ(links.size(), 1);
    EXPECT_EQ(links[0].api, QStringLiteral("ChooseCard"));
    EXPECT_EQ(links[0].param(QStringLiteral("Defined")), QStringLiteral("You"));
    EXPECT_EQ(links[0].param(QStringLiteral("Choices")), QStringLiteral("Elf"));
    EXPECT_EQ(links[0].param(QStringLiteral("ChoiceZone")), QStringLiteral("Hand,Battlefield"));
    EXPECT_EQ(links[0].param(QStringLiteral("ControlledByPlayer")), QStringLiteral("Chooser"));
    EXPECT_EQ(links[0].param(QStringLiteral("Mandatory")), QStringLiteral("True"));
    // Beholding more than one card is not one choice: it stays manual.
    EXPECT_FALSE(specOf(QStringLiteral("Behold<2/Elf>")).isSupported());
}

TEST(T8318CostPartsUnlessCostP2, AddCounterOnAnotherPermanentForTheTriggersPlayer)
{
    // Thelon's Chant / Tourach's Chant: the player who put the land onto the battlefield pays by putting a -1/-1
    // counter on a creature they control. The ChooseCard link names that player, so a non-caster payer is read.
    const UnlessSpec spec = specOf(QStringLiteral("AddCounter<1/M1M1/Creature.YouCtrl/a creature you control>"), "",
                                   QStringLiteral("DB$ DealDamage | Defined$ TriggeredCardController | "
                                                  "UnlessPayer$ TriggeredCardController"));
    ASSERT_TRUE(spec.isSupported()) << spec.unsupported.join(",").toStdString();
    EXPECT_EQ(spec.payer, UnlessSpec::Payer::Triggering);
    const QList<ScriptAbility> links = spec.paymentLinks();
    ASSERT_EQ(links.size(), 2);
    EXPECT_EQ(links[0].api, QStringLiteral("ChooseCard"));
    EXPECT_EQ(links[0].param(QStringLiteral("Defined")), QStringLiteral("TriggeredCardController"));
    // The ChooseCard facts mark "You" as the caster, while the pool is the chooser's own cards
    // (ControlledByPlayer$ Chooser): a YouCtrl filter would exclude them for any other payer.
    EXPECT_EQ(links[0].param(QStringLiteral("Choices")), QStringLiteral("Creature"));
    EXPECT_EQ(links[0].param(QStringLiteral("ControlledByPlayer")), QStringLiteral("Chooser"));
    EXPECT_EQ(links[1].api, QStringLiteral("PutCounter"));
    EXPECT_EQ(links[1].param(QStringLiteral("Defined")), QStringLiteral("Remembered"));
    EXPECT_EQ(links[1].param(QStringLiteral("CounterType")), QStringLiteral("M1M1"));
    // The caster's own form keeps the selector as written.
    const UnlessSpec own = specOf(QStringLiteral("AddCounter<1/M1M1/Creature.YouCtrl/a creature you control>"), "",
                                  QStringLiteral("DB$ Draw | UnlessPayer$ You"));
    ASSERT_TRUE(own.isSupported()) << own.unsupported.join(",").toStdString();
    EXPECT_EQ(own.paymentLinks().first().param(QStringLiteral("Choices")), QStringLiteral("Creature.YouCtrl"));
}

TEST(T8318CostPartsUnlessCostP2, CollectEvidenceIsAGraveyardPick)
{
    // Memory Vampire: collect evidence 9 exiles graveyard cards whose mana values total at least 9.
    const UnlessSpec spec = specOf(QStringLiteral("CollectEvidence<9>"), "",
                                   QStringLiteral("DB$ ImmediateTrigger | UnlessPayer$ You | UnlessSwitched$ True"));
    ASSERT_TRUE(spec.isSupported()) << spec.unsupported.join(",").toStdString();
    const QList<ScriptAbility> links = spec.paymentLinks();
    ASSERT_EQ(links.size(), 1);
    EXPECT_EQ(links[0].api, QStringLiteral("ChangeZone"));
    EXPECT_EQ(links[0].param(QStringLiteral("Origin")), QStringLiteral("Graveyard"));
    EXPECT_EQ(links[0].param(QStringLiteral("MinTotalCMC")), QStringLiteral("9"));
}
