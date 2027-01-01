/** @file train_t8_751_exchange_control_forms_test.cpp
 *  @brief ExchangeControl of a Remembered pair with no target of its own (Juxtapose, Karona): the support check no
 *         longer raises shape:noTarget. Forms the server cannot run yet (Gilded Drake's CantFizzle, the
 *         ExchangeControlVariant of Cultural Exchange) stay manual. Scripts are the Forge lines of the cards named.
 *  @ingroup Tests
 */

#include "game/server_card.h"
#include "server_test_helpers.h"

#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

QStringList faceReasons(const QString &text)
{
    const rules::CardScript script = rules::CardScript::parse(text);
    QStringList all;
    for (const auto &face : script.faces) {
        for (const rules::AbilitySupport &a : rules::checkSupport(face).abilities) {
            all.append(a.reasons);
        }
    }
    return all;
}

bool anyContains(const QStringList &reasons, const QString &needle)
{
    for (const QString &r : reasons) {
        if (r.contains(needle)) {
            return true;
        }
    }
    return false;
}

} // namespace

TEST(ExchangeControlForms, RememberedPairWithoutTargetIsNotNoTarget)
{
    const QStringList reasons = faceReasons(QStringLiteral(
        "Name:Test Karona\nManaCost:no cost\nTypes:Vanguard\n"
        "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Command | Execute$ TrigExchangeChoose | "
        "TriggerDescription$ x\n"
        "SVar:TrigExchangeChoose:DB$ ChooseCard | ValidTgts$ Opponent | Choices$ Permanent.TargetedPlayerCtrl | "
        "AtRandom$ True | Amount$ 1 | RememberChosen$ True | SubAbility$ ChooseYou\n"
        "SVar:ChooseYou:DB$ ChooseCard | Choices$ Permanent.YouCtrl | Amount$ 1 | AtRandom$ True | "
        "RememberChosen$ True | SubAbility$ DBExchange\n"
        "SVar:DBExchange:DB$ ExchangeControl | Defined$ Remembered | SubAbility$ DBCleanup\n"
        "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"));
    EXPECT_FALSE(anyContains(reasons, QStringLiteral("shape:noTarget"))) << reasons.join(", ").toStdString();
}

TEST(ExchangeControlForms, NoTargetAndNoDefinedStaysManual)
{
    const QStringList reasons =
        faceReasons(QStringLiteral("Name:Test Swap\nManaCost:1\nTypes:Sorcery\nA:SP$ ExchangeControl\n"));
    EXPECT_TRUE(anyContains(reasons, QStringLiteral("shape:noTarget"))) << reasons.join(", ").toStdString();
}

TEST(ExchangeControlForms, RememberedWithTargetCountStaysManual)
{
    const QStringList reasons = faceReasons(QStringLiteral(
        "Name:Test Swap\nManaCost:1\nTypes:Sorcery\nA:SP$ ExchangeControl | Defined$ Remembered | TargetMin$ 2\n"));
    EXPECT_TRUE(anyContains(reasons, QStringLiteral("shape:noTarget"))) << reasons.join(", ").toStdString();
}

TEST(ExchangeControlForms, ChooseCardAfterExchangeControlStaysManual)
{
    // Juxtapose shape: the artifact picks follow the creature swap, so they would be planned against the old
    // controllers (CR 608.2c); the resolve does not pause for them, so the chain stays manual.
    const QStringList reasons = faceReasons(QStringLiteral(
        "Name:Test Juxtapose\nManaCost:no cost\nTypes:Vanguard\n"
        "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Command | Execute$ ChooseYou | "
        "TriggerDescription$ x\n"
        "SVar:ChooseYou:DB$ ChooseCard | Choices$ Creature.YouCtrl | Amount$ 1 | AtRandom$ True | "
        "RememberChosen$ True | SubAbility$ ChooseOpp\n"
        "SVar:ChooseOpp:DB$ ChooseCard | Choices$ Creature.OppCtrl | Amount$ 1 | AtRandom$ True | "
        "RememberChosen$ True | SubAbility$ DBExchangeCreature\n"
        "SVar:DBExchangeCreature:DB$ ExchangeControl | Defined$ Remembered | SubAbility$ DBClear\n"
        "SVar:DBClear:DB$ Cleanup | ClearRemembered$ True | SubAbility$ ChooseArtifactYou\n"
        "SVar:ChooseArtifactYou:DB$ ChooseCard | Choices$ Artifact.YouCtrl | Amount$ 1 | AtRandom$ True | "
        "RememberChosen$ True\n"));
    EXPECT_TRUE(anyContains(reasons, QStringLiteral("prompt:after-"))) << reasons.join(", ").toStdString();
}
