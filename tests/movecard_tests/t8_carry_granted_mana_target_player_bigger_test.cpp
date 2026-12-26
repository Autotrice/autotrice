// Bigger on the Inside: a granted `AB$ Mana | ValidTgts$ Player | Defined$ Targeted` with a cascade-granting Effect.
// Scripts are copied shapes in Forge syntax.

#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

#include <libcockatrice/rng/rng_abstract.h>

using namespace rules;

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{
const char *kBigger =
    "Name:Test Bigger\nManaCost:3 R G\nTypes:Enchantment Aura\nK:Enchant:Artifact,Land:artifact or land\n"
    "S:Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Permanent | AddAbility$ ABMana\n"
    "SVar:ABMana:AB$ Mana | Cost$ T | Defined$ Targeted | ValidTgts$ Player | Produced$ Any | Amount$ 2 | "
    "SubAbility$ DBEffect\n"
    "SVar:DBEffect:DB$ Effect | StaticAbilities$ GrantCascade | EffectOwner$ Targeted | ForgetOnCast$ Card.YouCtrl\n"
    "SVar:GrantCascade:Mode$ Continuous | Affected$ Card.YouCtrl | AffectedZone$ Stack | AddKeyword$ Cascade | "
    "Description$ The next spell you cast this turn has cascade.\n";

QStringList reasonsOf(const QString &text)
{
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.vetoReasons + s.abilities.value(0).reasons;
}
} // namespace

TEST(BiggerOnTheInside, GrantedTargetedManaWithCascadeEffectIsSupported)
{
    EXPECT_EQ(reasonsOf(QString::fromLatin1(kBigger)), QStringList());
}

TEST(BiggerOnTheInside, DefinedTargetedStillNeedsAPlayerTarget)
{
    QString text = QString::fromLatin1(kBigger);
    text.replace(QStringLiteral("ValidTgts$ Player"), QStringLiteral("ValidTgts$ Creature"));
    EXPECT_FALSE(reasonsOf(text).isEmpty());
}
