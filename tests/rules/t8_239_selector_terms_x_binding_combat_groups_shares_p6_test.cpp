// t8-239 part 6 (+ merged t8-240): shares-with references: `Remembered.ExiledWithSource`, `ValidExile <selector>`,
// `RememberedLKI`, `Valid <selector>`, `Convoked`, `sharesAllCardTypesWithOther`, `sharesControllerWith`.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_spellcast.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{
bool selectorOk(const char *text)
{
    return ValidSelector::parse(QString::fromLatin1(text)).isSupported();
}

QString reasons(const QString &face)
{
    const FaceSupport support = checkSupport(CardScript::parse(face).faces[0]);
    QStringList all = support.vetoReasons;
    for (const AbilitySupport &ability : support.abilities) {
        all.append(ability.reasons);
    }
    return all.join(QStringLiteral(";"));
}
} // namespace

TEST(T8_239SharesP6, SharesNameWithRememberedExiledWithSource)
{
    EXPECT_TRUE(selectorOk("Card.Vampire+sharesNameWith Remembered.ExiledWithSource"));
}

TEST(T8_239SharesP6, SharesCardTypeWithValidExile)
{
    EXPECT_TRUE(selectorOk("Card.sharesCardTypeWith ValidExile Card.ExiledWithSource"));
    EXPECT_TRUE(selectorOk("Land.sharesCardTypeWith ValidExile Card.ExiledWithSource"));
}

TEST(T8_239SharesP6, NotSharesColorWithValidCreatureYouCtrl)
{
    EXPECT_TRUE(selectorOk("Creature.OppCtrl+!SharesColorWith Valid Creature.YouCtrl"));
}

// Still manual: the facts carry no convoked set / card-type set of the reference / controller of a reference.
TEST(T8_239SharesP6, NotSharesCreatureTypeWithConvokedStaysRefused)
{
    EXPECT_FALSE(selectorOk("Creature.!sharesCreatureTypeWith Convoked"));
}

TEST(T8_239SharesP6, DoesNotShareNameWithRoomYouCtrlIsNotRewritten)
{
    // `Room.YouCtrl` is already a name reference: it stays supported as itself, not rewritten to a nested selector.
    EXPECT_TRUE(selectorOk("Card.doesNotShareNameWith Room.YouCtrl"));
}

TEST(T8_239SharesP6, DoesNotShareNameWithAuraYouCtrl)
{
    EXPECT_TRUE(selectorOk("Aura.CanEnchantSource+doesNotShareNameWith Aura.YouCtrl"));
}

// Still manual: the facts carry no convoked set / card-type set of the reference / controller of a reference.
TEST(T8_239SharesP6, SharesAllCardTypesWithOtherRememberedStaysRefused)
{
    EXPECT_FALSE(selectorOk("Card.sharesAllCardTypesWithOther Remembered"));
}

// CR 608.2h: the type test needs the permanent's last-known battlefield types; the remembered slot would read the
// card now in the graveyard/exile, so the form stays refused.
TEST(T8_239SharesP6, SharesCardTypeWithRememberedLKIStaysRefused)
{
    EXPECT_FALSE(selectorOk("Card.sharesCardTypeWith RememberedLKI"));
}

// Still manual: the facts carry no convoked set / card-type set of the reference / controller of a reference.
TEST(T8_239SharesP6, SharesControllerWithTriggeredCardPlusLandStaysRefused)
{
    EXPECT_FALSE(selectorOk("TriggeredCard.sharesControllerWith+Land"));
}

TEST(T8_239SharesP6, CircleOfConfinementCardIsClean)
{
    EXPECT_EQ(reasons(QStringLiteral(
                  "Name:T1\nManaCost:1 W\nTypes:Enchantment\n"
                  "T:Mode$ SpellCast | ValidCard$ Card.Vampire+sharesNameWith Remembered.ExiledWithSource | "
                  "ValidActivatingPlayer$ Opponent | TriggerZones$ Battlefield | Execute$ TrigGainLife\n"
                  "SVar:TrigGainLife:DB$ GainLife | Defined$ You | LifeAmount$ 2\n")),
              QString());
}

TEST(T8_239SharesP6, InvokePrejudiceCardIsClean)
{
    EXPECT_EQ(
        reasons(QStringLiteral(
                    "Name:T2\nManaCost:U U U U\nTypes:Enchantment\n"
                    "T:Mode$ SpellCast | ValidCard$ Creature.OppCtrl+!SharesColorWith Valid Creature.YouCtrl | "
                    "Execute$ TrigCounter | TriggerZones$ Battlefield\n"
                    "SVar:TrigCounter:DB$ Counter | Defined$ TriggeredSpellAbility | UnlessCost$ X | UnlessPayer$ "
                    "TriggeredActivator\nSVar:X:TriggeredCard$CardManaCost\n"))
            .toStdString(),
        "");
}

// A shares-with `Valid <selector>` reference on any other trigger stays refused: only a SpellCast offer fills it.
TEST(T8_239SharesP6, ValidRefOnChangesZoneTriggerStaysRefused)
{
    EXPECT_NE(reasons(QStringLiteral(
                  "Name:T3\nManaCost:2\nTypes:Enchantment\n"
                  "T:Mode$ ChangesZone | ValidCard$ Creature.OppCtrl+!SharesColorWith Valid Creature.YouCtrl | "
                  "Origin$ Any | Destination$ Battlefield | TriggerZones$ Battlefield | Execute$ TrigGain\n"
                  "SVar:TrigGain:DB$ GainLife | Defined$ You | LifeAmount$ 1\n")),
              QString());
}

static const char *kGatekeeper =
    "Name:T4\nManaCost:1 R\nTypes:Creature Vampire\nPT:2/1\n"
    "T:Mode$ LandPlayed | ValidCard$ Land.sharesCardTypeWith ValidExile Card.ExiledWithSource | TriggerZones$ "
    "Battlefield | Execute$ TrigDamage\n"
    "T:Mode$ SpellCast | ValidCard$ Card.sharesCardTypeWith ValidExile Card.ExiledWithSource | ValidActivatingPlayer$ "
    "Player | TriggerZones$ Battlefield | Execute$ TrigDamage\n"
    "SVar:TrigDamage:DB$ DealDamage | NumDmg$ 2 | Defined$ TriggeredCardController\n";

// A `ValidExile` reference is filled by no trigger offer: both Cemetery Gatekeeper triggers stay manual.
TEST(T8_239SharesP6, ValidExileRefOnSpellCastAndLandPlayedStaysRefused)
{
    const QString r = reasons(QString::fromLatin1(kGatekeeper));
    EXPECT_TRUE(r.contains(QStringLiteral("trigger-valid:Land.sharesCardTypeWith ValidExile"))) << r.toStdString();
    EXPECT_TRUE(r.contains(QStringLiteral("trigger-valid:Card.sharesCardTypeWith ValidExile"))) << r.toStdString();
}

// Reweave / Chaotic Transformation: the LKI type reference stays refused.
TEST(T8_239SharesP6, RememberedLKIDigUntilStaysRefused)
{
    const QString r = reasons(QStringLiteral(
        "Name:T5\nManaCost:5 U\nTypes:Instant\n"
        "A:SP$ SacrificeAll | Defined$ Targeted | ValidTgts$ Permanent | SubAbility$ DBDig | RememberSacrificed$ True\n"
        "SVar:DBDig:DB$ DigUntil | Defined$ RememberedController | Valid$ Permanent.sharesCardTypeWith RememberedLKI | "
        "FoundDestination$ Battlefield | RevealedDestination$ Library | Shuffle$ True\n"));
    EXPECT_FALSE(r.isEmpty());
}

// Light-Paws: the `doesNotShareNameWith Aura.YouCtrl` search filter is still parsed as a supported selector.
TEST(T8_239SharesP6, LightPawsSearchFilterParses)
{
    EXPECT_TRUE(selectorOk("Aura.CanEnchantSource+doesNotShareNameWith Aura.YouCtrl"));
}
