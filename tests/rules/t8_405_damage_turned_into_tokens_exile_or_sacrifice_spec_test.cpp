// t8-405: damage turned into tokens, exile or sacrifice. This slice's one card-clearing shape: a DamageDone run
// chain whose Dig link names the replaced target (Crumbling Sanctuary exiles that many cards of the damaged
// player's library). Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/replacement_spec.h>

using namespace rules;

namespace
{
struct Parsed
{
    CardFace face;
    ReplacementSpec spec;
};

Parsed parseCard(const QString &line, const QStringList &svars = {})
{
    Parsed p;
    const CardScript script =
        CardScript::parse(QStringLiteral("Name:Test\nManaCost:1\nTypes:Artifact\nR:") + line + QLatin1Char('\n'));
    p.face = script.faces[0];
    for (const QString &svar : svars) {
        const int colon = svar.indexOf(QLatin1Char(':'));
        p.face.svars.insert(svar.left(colon), svar.mid(colon + 1));
    }
    p.spec = ReplacementSpec::parse(p.face, p.face.replacements[0]);
    return p;
}

const QString kLine = QStringLiteral("Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Player | "
                                     "ReplaceWith$ ExileTop | ExecuteMode$ PerTarget");
const QStringList kSvars = {
    QStringLiteral("ExileTop:DB$ Dig | Defined$ ReplacedTarget | DigNum$ X | ChangeNum$ All | DestinationZone$ Exile"),
    QStringLiteral("X:ReplaceCount$DamageAmount")};
} // namespace

TEST(T8405DamageTurnedIntoTokensExileOrSacrifice, DigBodyExilesFromTheReplacedPlayersLibrary)
{
    // Crumbling Sanctuary: any damage to a player exiles that many cards from that player's library.
    const Parsed p = parseCard(kLine, kSvars);
    EXPECT_EQ(p.spec.kind, ReplacementSpec::DamageBodyLine);
    EXPECT_EQ(p.spec.damageBody().api, ReplacementSpec::DamageBody::Chain);
    EXPECT_TRUE(p.spec.bodySupported(p.face)) << p.spec.reason().toStdString();
    EXPECT_TRUE(p.spec.isApplied());
}

TEST(T8405DamageTurnedIntoTokensExileOrSacrifice, DigBodyStillRefusesAPlayerItCannotName)
{
    // The same shape with a player word the body cannot resolve stays manual.
    const Parsed p = parseCard(
        QStringLiteral("Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Player | ReplaceWith$ ExileTop"),
        {QStringLiteral("ExileTop:DB$ Dig | Defined$ Targeted | DigNum$ X | ChangeNum$ All | DestinationZone$ Exile"),
         QStringLiteral("X:ReplaceCount$DamageAmount")});
    EXPECT_FALSE(p.spec.bodySupported(p.face));
}
