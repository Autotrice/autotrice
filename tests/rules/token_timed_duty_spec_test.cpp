// D4 DURATION-DUTIES: the timed AtEOT$ forms of a Token link. Ability lines are made up in Forge syntax.

#include <gtest/gtest.h>
#include <libcockatrice/rules/copy_spec.h>
#include <libcockatrice/rules/token_effect.h>

using namespace rules;

namespace
{
TokenEffect parse(const QString &atEot, const QString &extra = QString())
{
    return TokenEffect::parse(
        ScriptAbility::parse(QStringLiteral("SP$ Token | TokenScript$ a | AtEOT$ %1%2").arg(atEot, extra)));
}
} // namespace

TEST(TokenTimedDuty, EveryTimedFormParses)
{
    using E = TokenEffect::EndStep;
    const std::pair<const char *, E> forms[] = {
        {"Exile", E::Exile},
        {"Sacrifice", E::Sacrifice},
        {"Destroy", E::Destroy},
        {"ExileCombat", E::ExileCombat},
        {"SacrificeCombat", E::SacrificeCombat},
        {"YourSacrifice", E::YourSacrifice},
        {"YourExile", E::YourExile},
        {"YourSacrificeUpkeep", E::YourSacrificeUpkeep},
    };
    for (const auto &[text, value] : forms) {
        const TokenEffect effect = parse(QString::fromLatin1(text));
        EXPECT_TRUE(effect.unsupported.isEmpty()) << text;
        EXPECT_EQ(effect.atEot, value) << text;
    }
}

TEST(TokenTimedDuty, YourFormsOnlyForTheCastersOwnTokens)
{
    for (const char *form : {"YourSacrifice", "YourExile", "YourSacrificeUpkeep"}) {
        EXPECT_TRUE(parse(QString::fromLatin1(form), QStringLiteral(" | TokenOwner$ You")).unsupported.isEmpty())
            << form;
        for (const char *owner : {"Opponent", "TargetedPlayer", "Player"}) {
            const TokenEffect effect =
                parse(QString::fromLatin1(form), QStringLiteral(" | TokenOwner$ %1").arg(QLatin1String(owner)));
            EXPECT_TRUE(effect.unsupported.contains(QStringLiteral("token-param:Token.AtEOT"))) << form << " " << owner;
        }
    }
    // The owner given before the duty is read the same.
    const TokenEffect first = TokenEffect::parse(
        ScriptAbility::parse(QStringLiteral("SP$ Token | TokenScript$ a | TokenOwner$ Opponent | AtEOT$ YourExile")));
    EXPECT_TRUE(first.unsupported.contains(QStringLiteral("token-param:Token.AtEOT")));
    // The plain forms keep working for another owner.
    EXPECT_TRUE(parse(QStringLiteral("Sacrifice"), QStringLiteral(" | TokenOwner$ Opponent")).unsupported.isEmpty());
}

TEST(TokenTimedDuty, UnknownValuesStillRefused)
{
    EXPECT_EQ(parse(QStringLiteral("Library")).unsupported, QStringList{"token-param:Token.AtEOT"});
    EXPECT_EQ(parse(QStringLiteral("YourSacrificeLater")).unsupported, QStringList{"token-param:Token.AtEOT"});
}

namespace
{
CopySpec copy(const QString &atEot)
{
    CopySpec spec;
    EXPECT_TRUE(CopySpec::parse(
        ScriptAbility::parse(QStringLiteral("SP$ CopyPermanent | Defined$ Self | AtEOT$ %1").arg(atEot)), {}, spec));
    return spec;
}
} // namespace

// #2193 made CopyPermanent read AtEOT$ through the shared end-step table, so the copy handler arms every timed form
// the duty runner knows. Values outside that table still stay manual.
TEST(TokenTimedDuty, CopyPermanentRunsTheEndStepFormsAndRefusesTheRest)
{
    for (const char *form : {"ExileCombat", "SacrificeCombat", "YourSacrifice", "YourExile", "YourSacrificeUpkeep"}) {
        EXPECT_TRUE(copy(QString::fromLatin1(form)).isSupported()) << form;
    }
    EXPECT_TRUE(copy(QStringLiteral("Exile")).isSupported());
    for (const char *form : {"Library", "YourSacrificeLater"}) {
        const CopySpec spec = copy(QString::fromLatin1(form));
        EXPECT_FALSE(spec.isSupported()) << form;
        EXPECT_TRUE(spec.unsupported.contains(QStringLiteral("param:CopyPermanent.AtEOT"))) << form;
    }
}
