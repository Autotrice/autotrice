// Continuous static keys (part 2 of 3, part 2 of 4): the granted-ability keys of a Continuous
// static -- AddAbility with its Mana, ManaReflected, ControlPlayer and plain forms.
//
// Card scripts are the real Forge ones (Phyrexian Adapter, Hankyu, Under-Construction Skyscraper,
// Way of the Pyromancer, Bigger on the Inside, Tazri, The Dominion Bracelet, Dakkon Blackblade
// Avatar) or made-up cards with the same shape. The support check is the one the coverage dump
// uses: no veto reason means the server runs every layer the line changes.

#include <gtest/gtest.h>
#include <libcockatrice/rules/ability_grant.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/mana_ability.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QString cardText(const QString &line, const QString &extra = QString())
{
    return QStringLiteral("Name:Test\nManaCost:2\nTypes:Enchantment\nS:") + line + QLatin1Char('\n') + extra;
}

QStringList vetoOf(const QString &text)
{
    return checkSupport(CardScript::parse(text).faces[0]).vetoReasons;
}

CardFace grantorFace()
{
    return CardScript::parse(QStringLiteral("Name:Test\nTypes:Artifact\nSVar:Rider:DB$ Scry | ScryNum$ 1\n")).faces[0];
}
} // namespace

// --- A granted line's own shape is judged before the grant is run -------------------------------

TEST(T8_310ContinuousStaticKeysPart2, AGrantedMillManaLineStaysManual)
{
    // Mill is charged from the printed line's index, which a granted line does not have.
    const ScriptAbility granted = ScriptAbility::parse(QStringLiteral("AB$ Mana | Cost$ Mill<2> | Produced$ C"));
    const CardFace grantor = grantorFace();
    const ManaAbility mana = parseGrantedMana(grantor, granted, QStringLiteral("G:0:0:Mill"));
    EXPECT_TRUE(mana.unsupported.contains(QStringLiteral("grant:Mana.cost")))
        << mana.unsupported.join(',').toStdString();
}

TEST(T8_310ContinuousStaticKeysPart2, AGrantedManaRiderStaysManual)
{
    // Under-Construction Skyscraper: a rider's SVar lives on the grantor's face while the mana path
    // reads the receiver's.
    const ScriptAbility granted =
        ScriptAbility::parse(QStringLiteral("AB$ Mana | Cost$ T | Produced$ Combo W B G C | SubAbility$ Rider"));
    const ManaAbility mana = parseGrantedMana(grantorFace(), granted, QStringLiteral("G:0:0:Rider"));
    EXPECT_TRUE(mana.unsupported.contains(QStringLiteral("grant:Mana.rider")))
        << mana.unsupported.join(',').toStdString();
}

TEST(T8_310ContinuousStaticKeysPart2, AGrantedManaLineWithATargetStaysManual)
{
    // Bigger on the Inside: the granted ability targets a player, and a granted mana line is one tap
    // with no targeting step to answer it.
    const ScriptAbility granted = ScriptAbility::parse(
        QStringLiteral("AB$ Mana | Cost$ T | Defined$ Targeted | ValidTgts$ Player | Produced$ Any | Amount$ 2"));
    const ManaAbility mana = parseGrantedMana(grantorFace(), granted, QStringLiteral("G:0:0:Targeted"));
    EXPECT_TRUE(mana.unsupported.contains(QStringLiteral("grant:Mana.target")))
        << mana.unsupported.join(',').toStdString();
    const QStringList veto = vetoOf(cardText(
        QStringLiteral("Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Permanent | AddAbility$ ABMana"),
        QStringLiteral("SVar:ABMana:AB$ Mana | Cost$ T | Defined$ Targeted | ValidTgts$ Player | Produced$ Any | "
                       "Amount$ 2\n")));
    EXPECT_FALSE(veto.isEmpty()) << veto.join(',').toStdString();
}
