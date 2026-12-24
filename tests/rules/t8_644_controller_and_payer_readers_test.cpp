// t8-644: controller and payer readers. Scripts are made-up cards except where the shape needs a full chain.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/unless_spec.h>

using namespace rules;

namespace
{
bool abilitySupported(const char *text, const QString &prefix)
{
    const FaceSupport s = checkSupport(CardScript::parse(QString::fromUtf8(text)).faces[0]);
    bool any = false;
    for (const AbilitySupport &a : s.abilities) {
        if (a.source.startsWith(prefix)) {
            any = true;
            if (!a.supported) {
                return false;
            }
        }
    }
    return any;
}

QStringList reasonsOf(const char *text)
{
    const FaceSupport s = checkSupport(CardScript::parse(QString::fromUtf8(text)).faces[0]);
    QStringList out;
    for (const AbilitySupport &a : s.abilities) {
        out += a.reasons;
    }
    return out;
}
} // namespace

// Cumulative upkeep paid by putting a counter on a creature an opponent controls: one pick per age counter.
TEST(T8644ControllerPayerTest, CumulativeUpkeepAddCounterOnOtherPermanentSupported)
{
    EXPECT_TRUE(abilitySupported(
        "Name:Test\nManaCost:1 G\nTypes:Creature Treefolk\nPT:5/5\n"
        "K:Cumulative upkeep:AddCounter<1/P1P1/Creature.OppCtrl/creature an opponent controls>:Put a counter.\n",
        QStringLiteral("T:")));
}

// The pick is of an opponent's permanent: the pool must not be narrowed to the chooser's own cards.
TEST(T8644ControllerPayerTest, OpponentPermanentPickIsNotLimitedToTheChoosersOwnCards)
{
    const QString cost = QStringLiteral("AddCounter<1/P1P1/Creature.OppCtrl/creature an opponent controls>");
    const UnlessSpec spec = UnlessSpec::parse(ScriptAbility::parse(
        QStringLiteral("DB$ Sacrifice | Defined$ Self | UnlessPayer$ You | UnlessPerCounter$ AGE | UnlessCost$ ") +
        cost));
    ASSERT_TRUE(spec.isSupported()) << spec.unsupported.join(",").toStdString();
    const QList<ScriptAbility> links = spec.paymentLinks();
    ASSERT_FALSE(links.isEmpty());
    EXPECT_EQ(links[0].api, QStringLiteral("ChooseCard"));
    EXPECT_EQ(links[0].param(QStringLiteral("Choices")), QStringLiteral("Creature.OppCtrl"));
    EXPECT_FALSE(links[0].has(QStringLiteral("ControlledByPlayer")));

    const UnlessSpec own = UnlessSpec::parse(
        ScriptAbility::parse(QStringLiteral("DB$ Sacrifice | Defined$ Self | UnlessPayer$ You | UnlessCost$ "
                                            "AddCounter<1/P1P1/Creature.YouCtrl/a creature you control>")));
    ASSERT_TRUE(own.isSupported());
    EXPECT_EQ(own.paymentLinks()[0].param(QStringLiteral("ControlledByPlayer")), QStringLiteral("Chooser"));
}

TEST(T8644ControllerPayerTest, CumulativeUpkeepOtherCostsStillSupported)
{
    EXPECT_TRUE(abilitySupported("Name:Test\nManaCost:1 G\nTypes:Creature Treefolk\nPT:5/5\n"
                                 "K:Cumulative upkeep:PayLife<1>\n",
                                 QStringLiteral("T:")));
}

// A per-counter cost that is not per-counter scalable (ExileAnyGrave) is still refused.
TEST(T8644ControllerPayerTest, UnscalableCostPerCounterStaysManual)
{
    EXPECT_FALSE(abilitySupported("Name:Test\nManaCost:1 G\nTypes:Creature Treefolk\nPT:5/5\n"
                                  "K:Cumulative upkeep:RemoveAnyCounter<1/Any/Creature.YouCtrl>\n",
                                  QStringLiteral("T:")));
}

// ControlSpell with TargetValidTargeting$ (the spell must target a single permanent or player).
TEST(T8644ControllerPayerTest, ControlSpellTargetValidTargetingSupported)
{
    EXPECT_TRUE(abilitySupported("Name:Test\nManaCost:1 R R\nTypes:Instant\n"
                                 "A:SP$ ControlSpell | ValidTgts$ Card | TargetType$ Spell.numTargets EQ1 | "
                                 "TargetValidTargeting$ Permanent.inRealZoneBattlefield,Player | Mode$ Gain\n",
                                 QStringLiteral("A:")));
}

TEST(T8644ControllerPayerTest, ControlSpellTargetValidTargetingNeedsATarget)
{
    EXPECT_FALSE(abilitySupported("Name:Test\nManaCost:1 R R\nTypes:Instant\n"
                                  "A:SP$ ControlSpell | Defined$ Targeted | TargetValidTargeting$ Player | "
                                  "Mode$ Gain\n",
                                  QStringLiteral("A:")));
}

TEST(T8644ControllerPayerTest, ControlSpellEmptyTargetValidTargetingStaysManual)
{
    EXPECT_FALSE(abilitySupported("Name:Test\nManaCost:1 R R\nTypes:Instant\n"
                                  "A:SP$ ControlSpell | ValidTgts$ Card | TargetType$ Spell | "
                                  "TargetValidTargeting$ | Mode$ Gain\n",
                                  QStringLiteral("A:")));
}

// Sword of the Ages: a cost with two sacrifice parts is not recorded, so SacrificedCards has no producer.
TEST(T8644ControllerPayerTest, SacrificedCardsFromTwoSacrificePartsStaysManual)
{
    const QStringList reasons = reasonsOf(
        "Name:Test\nManaCost:6\nTypes:Artifact\n"
        "A:AB$ DealDamage | Cost$ T Sac<1/CARDNAME> Sac<X/Creature.Other/creature> | NumDmg$ Y | ValidTgts$ Any | "
        "SubAbility$ DBExile\n"
        "SVar:DBExile:DB$ ChangeZone | Defined$ SacrificedCards | Origin$ Graveyard | Destination$ Exile\n"
        "SVar:X:Count$xPaid\nSVar:Y:Sacrificed$CardPower\n");
    EXPECT_TRUE(reasons.contains(QStringLiteral("defined:ChangeZone.SacrificedCards-without-producer")));
}
