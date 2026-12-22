// Continuous static keys (part 2 of 3, part 2 of 4): the granted-ability keys of a Continuous
// static -- AddAbility with its Mana, ManaReflected, ControlPlayer and plain forms.
//
// Card scripts are the real Forge ones (Phyrexian Adapter, Hankyu, Under-Construction Skyscraper,
// Way of the Pyromancer, Bigger on the Inside, Tazri, The Dominion Bracelet, Dakkon Blackblade
// Avatar). The support check is the one the coverage dump uses: no veto reason means the server
// runs every layer the line changes.

#include <gtest/gtest.h>
#include <libcockatrice/rules/ability_grant.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/mana_ability.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
const char *kWayOfThePyromancer = R"(Name:Way of the Pyromancer
ManaCost:1 R
Types:Legendary Enchantment
S:Mode$ Continuous | Affected$ Planeswalker.YouCtrl | AddAbility$ PWPyromancer | Description$ Planeswalkers you control have "[+1]: Add {R}."
SVar:PWPyromancer:AB$ Mana | Cost$ AddCounter<1/LOYALTY> | Planeswalker$ True | Produced$ R | AILogic$ ManaRitual | AINoRecursiveCheck$ True | SpellDescription$ Add {R}.
)";

QString cardText(const QString &line, const QString &extra = QString())
{
    return QStringLiteral("Name:Test\nManaCost:2\nTypes:Enchantment\nS:") + line + QLatin1Char('\n') + extra;
}

QStringList vetoOf(const QString &text)
{
    return checkSupport(CardScript::parse(text).faces[0]).vetoReasons;
}
} // namespace

// --- A granted Mana line with a loyalty cost --------------------------------------------------

TEST(T8_310ContinuousStaticKeysPart2, GrantedLoyaltyManaIsRead)
{
    // Way of the Pyromancer: each planeswalker you control has "[+1]: Add {R}". The mana path pays a
    // loyalty cost on the permanent that has the ability; a granted line's cost is read from the
    // ManaAbility record because there is no printed ability index to re-read it from.
    const CardFace face = CardScript::parse(QString::fromUtf8(kWayOfThePyromancer)).faces[0];
    ASSERT_FALSE(face.statics.isEmpty());
    const ScriptAbility line = face.statics.first();
    const AbilityGrant grant = AbilityGrant::parse(line, face);
    EXPECT_TRUE(grant.present);
    EXPECT_TRUE(grant.supported()) << grant.unsupported.join(',').toStdString();
    EXPECT_TRUE(grant.manaOnly);
    EXPECT_EQ(grant.manaAbilities, QStringList({"PWPyromancer"}));
    const QStringList veto = checkSupport(face).vetoReasons;
    EXPECT_TRUE(veto.isEmpty()) << veto.join(',').toStdString();
}

TEST(T8_310ContinuousStaticKeysPart2, TheGrantedLoyaltyCostIsOnTheRecord)
{
    const ScriptAbility granted =
        ScriptAbility::parse(QStringLiteral("AB$ Mana | Cost$ AddCounter<1/LOYALTY> | Planeswalker$ True | "
                                            "Produced$ R"));
    const CardFace grantor = CardScript::parse(QString::fromUtf8(kWayOfThePyromancer)).faces[0];
    const ManaAbility mana = parseGrantedMana(grantor, granted, QStringLiteral("G:0:0:PW"));
    EXPECT_TRUE(mana.unsupported.isEmpty()) << mana.unsupported.join(',').toStdString();
    EXPECT_TRUE(mana.loyaltyCost);
    EXPECT_EQ(mana.loyaltyDelta, 1);
}

TEST(T8_310ContinuousStaticKeysPart2, AGrantedLoyaltyMinusCostIsOnTheRecord)
{
    const ScriptAbility granted =
        ScriptAbility::parse(QStringLiteral("AB$ Mana | Cost$ SubCounter<2/LOYALTY> | Planeswalker$ True | "
                                            "Produced$ R"));
    const CardFace grantor = CardScript::parse(QString::fromUtf8(kWayOfThePyromancer)).faces[0];
    const ManaAbility mana = parseGrantedMana(grantor, granted, QStringLiteral("G:0:0:PW"));
    EXPECT_TRUE(mana.unsupported.isEmpty()) << mana.unsupported.join(',').toStdString();
    EXPECT_TRUE(mana.loyaltyCost);
    EXPECT_EQ(mana.loyaltyDelta, -2);
}

TEST(T8_310ContinuousStaticKeysPart2, AGrantedMillManaLineStaysManual)
{
    // Mill is charged from the printed line's index, which a granted line does not have.
    const ScriptAbility granted = ScriptAbility::parse(QStringLiteral("AB$ Mana | Cost$ Mill<2> | Produced$ C"));
    const CardFace grantor = CardScript::parse(QString::fromUtf8(kWayOfThePyromancer)).faces[0];
    const ManaAbility mana = parseGrantedMana(grantor, granted, QStringLiteral("G:0:0:Mill"));
    EXPECT_TRUE(mana.unsupported.contains(QStringLiteral("grant:Mana.cost")))
        << mana.unsupported.join(',').toStdString();
}

TEST(T8_310ContinuousStaticKeysPart2, AGrantedManaRiderStaysManual)
{
    // Under-Construction Skyscraper: a rider's SVar lives on the grantor's face while the mana path
    // reads the receiver's.
    const ScriptAbility granted = ScriptAbility::parse(
        QStringLiteral("AB$ Mana | Cost$ T | Produced$ Combo W B G C | SubAbility$ DBScry"));
    const CardFace grantor =
        CardScript::parse(QStringLiteral("Name:Test\nTypes:Artifact\nSVar:DBScry:DB$ Scry | ScryNum$ 1\n")).faces[0];
    const ManaAbility mana = parseGrantedMana(grantor, granted, QStringLiteral("G:0:0:Rider"));
    EXPECT_TRUE(mana.unsupported.contains(QStringLiteral("grant:Mana.rider")))
        << mana.unsupported.join(',').toStdString();
}

TEST(T8_310ContinuousStaticKeysPart2, AGrantedManaLineWithATargetStaysManual)
{
    // Bigger on the Inside: the granted ability targets a player, which the mana path does not read.
    const QString text = cardText(
        QStringLiteral("Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Permanent | AddAbility$ ABMana"),
        QStringLiteral("SVar:ABMana:AB$ Mana | Cost$ T | Defined$ Targeted | ValidTgts$ Player | Produced$ Any | "
                       "Amount$ 2\n"));
    const QStringList veto = vetoOf(text);
    EXPECT_FALSE(veto.isEmpty()) << veto.join(',').toStdString();
}
