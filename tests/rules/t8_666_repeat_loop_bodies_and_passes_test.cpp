/** @file t8_666_repeat_loop_bodies_and_passes_test.cpp
 *  @brief T8-666: a RepeatEach pass over players reads `TwoPiles | ValidCards$ ... | Zone$ ...` (Make an Example,
 *         Stand or Fall): the handler gathers the zone's cards the selector names, so the loop is no longer refused.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

namespace
{
QStringList reasonsOf(const QString &script)
{
    const rules::FaceSupport support = rules::checkSupport(rules::CardScript::parse(script).faces[0]);
    QStringList all = support.vetoReasons;
    for (const rules::AbilitySupport &a : support.abilities) {
        all.append(a.reasons);
    }
    return all;
}

QString loop(const QString &valid, const QString &zone)
{
    return QStringLiteral("Name:Test Piles\nManaCost:1\nTypes:Sorcery\n"
                          "A:SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBPiles\n"
                          "SVar:DBPiles:DB$ TwoPiles | Defined$ Remembered | Separator$ Remembered | Chooser$ You | "
                          "ValidCards$ %1 | Zone$ %2 | ChosenPile$ DBKeep\n"
                          "SVar:DBKeep:DB$ ChangeZone | Defined$ Remembered | Origin$ Battlefield | "
                          "Destination$ Graveyard\n")
        .arg(valid, zone);
}
} // namespace

TEST(T8666RepeatLoopBodiesAndPasses, TwoPilesValidCardsIsReadInAPlayerPass)
{
    for (const char *valid : {"Creature.RememberedPlayerCtrl", "Creature.withoutFlying+RememberedPlayerCtrl"}) {
        const QStringList reasons = reasonsOf(loop(QLatin1String(valid), QStringLiteral("Battlefield")));
        EXPECT_FALSE(reasons.contains(QStringLiteral("repeat:TwoPiles.ValidCards"))) << reasons.join(",").toStdString();
    }
}

TEST(T8666RepeatLoopBodiesAndPasses, AnUnreadableZoneStaysManual)
{
    const QStringList reasons =
        reasonsOf(loop(QStringLiteral("Creature.RememberedPlayerCtrl"), QStringLiteral("Nowhere")));
    EXPECT_FALSE(reasons.isEmpty());
}
