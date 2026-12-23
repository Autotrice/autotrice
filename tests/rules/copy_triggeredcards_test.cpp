// Defined$ TriggeredCards (CopyPermanent): one token copy per card in a Mode$ ChangesZoneAll trigger's own
// batch (e.g. Kambal, Profiteering Mayor: "for each of them, create a tapped token that's a copy of it").

#include <gtest/gtest.h>
#include <libcockatrice/rules/copy_spec.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
CopySpec parseLine(const QString &abilityText, const QMap<QString, QString> &svars = {})
{
    CopySpec spec;
    const ScriptAbility line = ScriptAbility::parse(abilityText);
    EXPECT_TRUE(CopySpec::parse(line, svars, spec)) << abilityText.toStdString();
    return spec;
}
} // namespace

TEST(CopyTriggeredCards, ParsesSupported)
{
    const CopySpec s = parseLine("DB$ CopyPermanent | Defined$ TriggeredCards | TokenTapped$ True");
    EXPECT_EQ(s.defined, "TriggeredCards");
    EXPECT_TRUE(s.tapped);
    EXPECT_TRUE(s.isSupported()) << s.unsupported.join(",").toStdString();
}

TEST(CopyTriggeredCards, ControllerIsRefused)
{
    const CopySpec s = parseLine("DB$ CopyPermanent | Defined$ TriggeredCards | Controller$ You");
    EXPECT_FALSE(s.isSupported());
    EXPECT_TRUE(s.unsupported.contains("param:CopyPermanent.Controller")) << s.unsupported.join(",").toStdString();
}

// TRIG-CTX: script_support's checkSupport chain gates CopyPermanent.TriggeredCards on the trigger actually
// supplying a ChangesZoneAll batch (TriggerScope::hasTriggeredCards); any other event leaves it manual.
TEST(CopyTriggeredCards, RequiresChangesZoneAllTrigger)
{
    const CardFace matching =
        CardScript::parse("Name:Test Creature Alpha\n"
                          "ManaCost:1 W B\n"
                          "Types:Legendary Creature Human Advisor\n"
                          "PT:2/4\n"
                          "T:Mode$ ChangesZoneAll | ValidCards$ Card.token+OppCtrl | Origin$ Any | "
                          "Destination$ Battlefield | TriggerZones$ Battlefield | "
                          "ActivationLimit$ 1 | Execute$ TrigCopy\n"
                          "SVar:TrigCopy:DB$ CopyPermanent | Defined$ TriggeredCards | "
                          "TokenTapped$ True\n")
            .faces.value(0);
    const FaceSupport matchingSupport = checkSupport(matching);
    EXPECT_FALSE(matchingSupport.vetoed) << matchingSupport.vetoReasons.join(",").toStdString();
    bool foundMatching = false;
    for (const AbilitySupport &a : matchingSupport.abilities) {
        if (!a.source.startsWith("T:")) {
            continue;
        }
        for (const QString &reason : a.reasons) {
            EXPECT_FALSE(reason.startsWith("defined:CopyPermanent.TriggeredCards")) << reason.toStdString();
        }
        EXPECT_TRUE(a.supported) << a.reasons.join(",").toStdString();
        foundMatching = true;
    }
    EXPECT_TRUE(foundMatching);

    const CardFace mismatched = CardScript::parse("Name:Not Kambal\n"
                                                   "ManaCost:1 W B\n"
                                                   "Types:Creature Human\n"
                                                   "PT:2/4\n"
                                                   "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | "
                                                   "ValidCard$ Card.Self | TriggerZones$ Battlefield | Execute$ TrigCopy\n"
                                                   "SVar:TrigCopy:DB$ CopyPermanent | Defined$ TriggeredCards | "
                                                   "TokenTapped$ True\n")
                                        .faces.value(0);
    const FaceSupport mismatchedSupport = checkSupport(mismatched);
    bool foundMismatchedReason = false;
    for (const AbilitySupport &a : mismatchedSupport.abilities) {
        if (a.reasons.contains("defined:CopyPermanent.TriggeredCards")) {
            foundMismatchedReason = true;
        }
    }
    EXPECT_TRUE(foundMismatchedReason);
}
