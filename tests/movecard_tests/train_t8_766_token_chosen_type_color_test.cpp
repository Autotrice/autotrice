/** @file t8_766_token_chosen_type_color_test.cpp
 *  @brief Token links with `TokenTypes$ ChosenType` / `TokenColors$ ChosenColor` (Riptide Replicator, Volrath's
 *         Laboratory): the support check reads them; named values stay manual. The server run is in animate_test.
 *  @ingroup Tests
 */

#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/choose_spec.h>
#include <libcockatrice/rules/script_support.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{
QStringList reasonsOf(const QString &ability)
{
    const rules::CardScript script = rules::CardScript::parse(
        QStringLiteral("Name:Test Lab\nManaCost:5\nTypes:Artifact\nA:AB$ Token | Cost$ 5 T | TokenScript$ lab | "
                       "TokenOwner$ You | ") +
        ability + QLatin1Char('\n'));
    QStringList all;
    for (const rules::AbilitySupport &a : rules::checkSupport(script.faces[0]).abilities) {
        all.append(a.reasons);
    }
    return all;
}
} // namespace

TEST(TokenChosenTypeColor, ChosenTypeAndColorAreSupported)
{
    const QStringList reasons = reasonsOf(QStringLiteral("TokenTypes$ ChosenType | TokenColors$ ChosenColor"));
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(", ").toStdString();
}

TEST(TokenChosenTypeColor, NamedTypesAndColorsStayManual)
{
    EXPECT_FALSE(reasonsOf(QStringLiteral("TokenTypes$ Elf")).isEmpty());
    EXPECT_FALSE(reasonsOf(QStringLiteral("TokenColors$ Green")).isEmpty());
    EXPECT_FALSE(reasonsOf(QStringLiteral("TokenColors$ ChosenType")).isEmpty());
}

TEST(TokenChosenTypeColor, EtbColorChoiceChainedToATypeChoiceStaysManual)
{
    // Riptide Replicator: "As it enters, choose a color and a creature type" is two chained choices; the enter paths
    // ask only the first, so the card must not read as supported.
    const rules::CardScript chained = rules::CardScript::parse(
        QStringLiteral("Name:Test Replicator\nManaCost:4\nTypes:Artifact\nK:ETBReplacement:Other:ChooseCol\n"
                       "SVar:ChooseCol:DB$ ChooseColor | Defined$ You | SubAbility$ ChooseCT\n"
                       "SVar:ChooseCT:DB$ ChooseType | Defined$ You | Type$ Creature\n"));
    const rules::EtbChooseSpec spec = rules::EtbChooseSpec::parse(chained.faces[0]);
    EXPECT_TRUE(spec.present);
    EXPECT_FALSE(spec.isReadable());
    EXPECT_TRUE(spec.unsupported.contains(QStringLiteral("etbchoose:subability")));

    const rules::CardScript plain = rules::CardScript::parse(
        QStringLiteral("Name:Test Rock\nManaCost:2\nTypes:Artifact\nK:ETBReplacement:Other:ChooseCol\n"
                       "SVar:ChooseCol:DB$ ChooseColor | Defined$ You\n"));
    EXPECT_TRUE(rules::EtbChooseSpec::parse(plain.faces[0]).isReadable());
}
