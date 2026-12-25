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
#include <libcockatrice/rules/script_support.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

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
