/** @file t8_835_remembered_conditions_and_dice_coin_test.cpp
 *  @brief Remembered-object conditions: the support check lets the chain through when an earlier link records them.
 *  @ingroup Tests
 */

#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{
QStringList reasonsOf(const char *text)
{
    const rules::CardScript script = rules::CardScript::parse(QString::fromUtf8(text));
    QStringList all;
    for (const auto &face : script.faces) {
        const rules::FaceSupport support = rules::checkSupport(face);
        for (const auto &ability : support.abilities) {
            for (const QString &r : ability.reasons) {
                all.append(r);
            }
        }
        for (const QString &r : support.vetoReasons) {
            all.append(r);
        }
    }
    return all;
}
} // namespace

TEST(T8835Remembered, DestroyLkiGatesTheDrawLikeBreakTheSpell)
{
    const QStringList reasons = reasonsOf(
        "Name:Test Break\nTypes:Instant\n"
        "A:SP$ Destroy | ValidTgts$ Enchantment | RememberLKI$ True | SubAbility$ DBDraw\n"
        "SVar:DBDraw:DB$ Draw | ConditionDefined$ RememberedLKI | ConditionPresent$ Permanent.YouCtrl,Card.token | "
        "ConditionCompare$ EQ1 | SubAbility$ DBCleanup\n"
        "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n");
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(",").toStdString();
}

// A chain that both reads and writes its own source's stored memory (Planetarium of Wan Shi Tong): the writer's own
// read is not a missing producer, the other trigger and the writer share the memory.
TEST(T8835Remembered, PlayThatReadsAndRemembersItsOwnMemoryIsSupported)
{
    const QStringList reasons = reasonsOf(
        "Name:Test Planetarium\nTypes:Legendary Artifact\n"
        "T:Mode$ Scry | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigPeek | PresentDefined$ Remembered "
        "| "
        "IsPresent$ Card.ThisTurnCast | PresentCompare$ EQ0\n"
        "T:Mode$ Surveil | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigPeek | Secondary$ True | "
        "PresentDefined$ Remembered | IsPresent$ Card.ThisTurnCast | PresentCompare$ EQ0\n"
        "SVar:TrigPeek:DB$ PeekAndReveal | NoReveal$ True | SubAbility$ TrigPlay\n"
        "SVar:TrigPlay:DB$ Play | Defined$ TopOfLibrary | WithoutManaCost$ True | ValidSA$ Spell | Optional$ True | "
        "RememberPlayed$ True | ConditionDefined$ Remembered | ConditionPresent$ Card.ThisTurnCast | "
        "ConditionCompare$ EQ0\n"
        "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Any | ValidCard$ Card.Self | Execute$ DBCleanup | "
        "Static$ True\n"
        "T:Mode$ TurnBegin | ValidPlayer$ Player | Execute$ DBCleanup | Static$ True\n"
        "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n");
    EXPECT_FALSE(reasons.contains(QStringLiteral("condition:Remembered-without-producer")))
        << reasons.join(",").toStdString();
}

// Undo/state: the support check changes no game state; a writer with any other defect keeps the card manual.
TEST(T8835Remembered, WriterWithAnotherReasonStaysManual)
{
    const QStringList reasons = reasonsOf(
        "Name:Test Planetarium Bad\nTypes:Legendary Artifact\n"
        "T:Mode$ Scry | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigPlay | PresentDefined$ Remembered "
        "| "
        "IsPresent$ Card.ThisTurnCast | PresentCompare$ EQ0\n"
        "SVar:TrigPlay:DB$ Play | Defined$ TopOfLibrary | WithoutManaCost$ True | ValidSA$ Spell | Optional$ True | "
        "RememberPlayed$ True | NoSuchParam$ True | ConditionDefined$ Remembered | ConditionPresent$ Card.ThisTurnCast "
        "| "
        "ConditionCompare$ EQ0\n");
    EXPECT_FALSE(reasons.isEmpty());
}
