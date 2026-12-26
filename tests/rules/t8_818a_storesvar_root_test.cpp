// t8-818a: a StoreSVar at the root of a chain makes its SVar readable by the links after
// it. The script mirrors the real Strategy, Schmategy.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
const char *kStrategy =
    "Name:Strategy, Schmategy\n"
    "ManaCost:1 R\n"
    "Types:Sorcery\n"
    "A:SP$ StoreSVar | SVar$ Left | Type$ Number | Expression$ 1 | SubAbility$ DBRepeat\n"
    "SVar:DBRepeat:DB$ Repeat | RepeatCheckSVar$ Left | RepeatSVarCompare$ GT0 | RepeatSubAbility$ Roll | "
    "StackDescription$ Roll a six-sided die. CARDNAME has the indicated effect.\n"
    "SVar:Roll:DB$ RollDice | ResultSubAbilities$ 1:DBNothing,2:DBArtif,3:DBLand,4:DBDamage,5:DBWheel,6:DBTwoMore | "
    "SubAbility$ DBDecr\n"
    "SVar:DBNothing:DB$ Pump | SpellDescription$ 1 — Do nothing.\n"
    "SVar:DBArtif:DB$ DestroyAll | ValidCards$ Artifact | SpellDescription$ 2 — Destroy all artifacts.\n"
    "SVar:DBLand:DB$ DestroyAll | ValidCards$ Land | SpellDescription$ 3 — Destroy all lands.\n"
    "SVar:DBDamage:DB$ DamageAll | ValidCards$ Creature | ValidPlayers$ Player | NumDmg$ 3 | SpellDescription$ 4 — "
    "CARDNAME deals 3 damage to each creature and each player.\n"
    "SVar:DBWheel:DB$ Discard | Mode$ Hand | Defined$ Player | SubAbility$ DBEachDraw | SpellDescription$ 5 — Each "
    "player discards their hand and draws seven cards.\n"
    "SVar:DBEachDraw:DB$ Draw | Defined$ Player | NumCards$ 7\n"
    "SVar:DBTwoMore:DB$ StoreSVar | SVar$ Left | Type$ CountSVar | Expression$ Left/Plus.2 | SpellDescription$ 6 — "
    "Repeat this process two more times.\n"
    "SVar:DBDecr:DB$ StoreSVar | SVar$ Left | Type$ CountSVar | Expression$ Left/Minus.1\n";

QString reasonsOf(const char *script)
{
    const FaceSupport s = checkSupport(CardScript::parse(QString::fromUtf8(script)).faces[0]);
    QStringList all;
    for (const auto &a : s.abilities) {
        if (!a.supported) {
            all += a.reasons;
        }
    }
    return all.join(QLatin1Char(','));
}
} // namespace

TEST(T8818aStoreSvarRoot, StrategySchmategyIsSupported)
{
    EXPECT_EQ(reasonsOf(kStrategy).toStdString(), "");
}
