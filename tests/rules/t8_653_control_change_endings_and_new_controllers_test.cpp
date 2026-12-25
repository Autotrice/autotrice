// T8-653: `NewController$ Opponent` on a single-card GainControl. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
/// The refusal reasons of every unsupported ability, empty when the face is fully supported.
std::string refusals(const char *text)
{
    const FaceSupport s = checkSupport(CardScript::parse(QString::fromLatin1(text)).faces[0]);
    QStringList out;
    for (const AbilitySupport &a : s.abilities) {
        if (!a.supported) {
            out.append(a.source + QLatin1Char(':') + a.reasons.join(QLatin1Char(',')));
        }
    }
    if (s.abilities.isEmpty()) {
        out.append(QStringLiteral("no abilities"));
    }
    const std::string r = out.join(QLatin1Char(';')).toStdString();
    if (!r.empty()) {
        fprintf(stderr, "error: REASONS %s\n", r.c_str());
    }
    return r;
}
} // namespace

TEST(T8653ControlChange, AnOpponentTakesTheSourceAfterALostFlip)
{
    EXPECT_EQ("", refusals("Name:Test Efreet\nManaCost:3 R\nTypes:Creature Efreet\nPT:5/2\n"
                           "T:Mode$ Attacks | ValidCard$ Card.Self | TriggerZones$ Battlefield | Execute$ DelayTrig\n"
                           "SVar:DelayTrig:DB$ DelayedTrigger | Mode$ Phase | Phase$ EndCombat | Execute$ TrigFlip\n"
                           "SVar:TrigFlip:DB$ FlipCoin | LoseSubAbility$ DBGive\n"
                           "SVar:DBGive:DB$ GainControl | Defined$ CorrectedSelf | NewController$ Opponent\n"));
}

TEST(T8653ControlChange, AFilterNamingSeveralPlayersStillRefuses)
{
    EXPECT_NE("", refusals("Name:Test Efreet\nManaCost:3 R\nTypes:Creature Efreet\nPT:5/2\n"
                           "A:AB$ GainControl | Cost$ T | Defined$ Self | NewController$ Player\n"));
}
