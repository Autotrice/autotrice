// t8-140: granted abilities, small single-effect pieces 2 of 2. Each line below is an example card's static; every
// key on it is owned by a reader, so checkSupport vetoes nothing. The shapes are the ones the example cards use.

#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/script_support.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

using namespace rules;

namespace
{
QStringList reasonsOf(const char *body, const char *types = "Enchantment")
{
    const QString text = QStringLiteral("Name:Test Static\nManaCost:2\nTypes:") + QLatin1String(types) +
                         QStringLiteral("\nS:") + QString::fromUtf8(body) + QLatin1Char('\n');
    return checkSupport(CardScript::parse(text).faces.value(0)).vetoReasons;
}

bool names(const QStringList &reasons, const char *reason)
{
    return reasons.contains(QLatin1String(reason));
}
} // namespace

// Deep Freeze: RemoveAllAbilities$ beside the colour layer (AddColor$) and the other layers of one line.
TEST(T8_140GrantedAbilitiesTest, RemoveAllAbilitiesLineWithAddColorIsRead)
{
    const QStringList reasons =
        reasonsOf("Mode$ Continuous | AffectedDefined$ Enchanted | SetPower$ 0 | SetToughness$ 4 | AddType$ Wall | "
                  "AddColor$ Blue | RemoveAllAbilities$ True | AddKeyword$ Defender");
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(',').toStdString();
}

// Eye of Nidhogg: RemoveCreatureTypes$ beside a Goad$ on the same type-changing line.
TEST(T8_140GrantedAbilitiesTest, RemoveCreatureTypesLineWithGoadIsRead)
{
    const QStringList reasons = reasonsOf(
        "Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | SetColor$ Black | AddType$ Dragon | "
        "RemoveCreatureTypes$ True | SetPower$ 4 | SetToughness$ 2 | AddKeyword$ Flying & Deathtouch | Goad$ True");
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(',').toStdString();
}

// Whipgrass Entangler: a granted combat static whose `Cost$` is a named SVar counting the board. The combat
// reader prices that SVar when attackers/blockers are declared.
TEST(T8_140GrantedAbilitiesTest, GrantedCombatStaticWithNamedCostIsRead)
{
    const QStringList reasons =
        reasonsOf("Mode$ Continuous | Affected$ Creature.YouCtrl | AddStaticAbility$ WhipBlock\n"
                  "SVar:WhipBlock:Mode$ CantBlockUnless | ValidCard$ Card.Self | Cost$ WhipNum\n"
                  "SVar:WhipNum:Count$Valid Creature.YouCtrl");
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(',').toStdString();
}

// Teferi's Talent: an Effect hosting CastWithFlash for loyalty abilities.
TEST(T8_140GrantedAbilitiesTest, EffectFlashForLoyaltyIsRead)
{
    const ScriptAbility link = ScriptAbility::parse("SP$ Effect | StaticAbilities$ Flash | Duration$ EOT");
    const EffectStaticSpec spec = EffectStaticSpec::parse(
        link, {{"Flash", "Mode$ CastWithFlash | ValidCard$ Planeswalker.YouCtrl | ValidSA$ Activated.Loyalty | "
                         "Caster$ You"}});
    EXPECT_TRUE(spec.supported()) << spec.reasons.join(',').toStdString();
}

// Tazri, Stalwart Survivor: a granted reflected mana ability keeps its `RestrictValid$`; the server's cost payer
// enforces the restriction when the mana is spent.
TEST(T8_140GrantedAbilitiesTest, GrantedManaReflectedRestrictionIsRead)
{
    const QStringList reasons =
        reasonsOf("Mode$ Continuous | Affected$ Creature.YouCtrl | AddAbility$ TazriMana\n"
                  "SVar:TazriMana:AB$ ManaReflected | Cost$ T | Valid$ Defined.Self | ColorOrType$ Color | "
                  "ReflectProperty$ Is | RestrictValid$ Activated.Creature+inZoneBattlefield");
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(',').toStdString();
}

// Way of the Pyromancer: a granted mana ability with a loyalty cost. The mana path reads loyalty costs from a
// printed `A:` line only, so the granted one stays manual (a planeswalker activation limit and timing would have
// to be paid through the granted key).
TEST(T8_140GrantedAbilitiesTest, GrantedManaWithLoyaltyCostStaysManual)
{
    const QStringList reasons =
        reasonsOf("Mode$ Continuous | Affected$ Planeswalker.YouCtrl | AddAbility$ PWPyro\n"
                  "SVar:PWPyro:AB$ Mana | Cost$ AddCounter<1/LOYALTY> | Planeswalker$ True | Produced$ R");
    EXPECT_TRUE(names(reasons, "granted:grant:Mana.cost")) << reasons.join(',').toStdString();
}

// Starfleet Communicator: `AttachedByValid <selector>` is the attached-card list matched against a nested selector,
// like the other attachment keywords (any attached card, not just an Aura or Equipment).
TEST(T8_140GrantedAbilitiesTest, AttachedByValidMatchesAnyAttachedCard)
{
    const ValidSelector selector = ValidSelector::parse("Creature+AttachedByValid Equipment");
    EXPECT_TRUE(selector.isSupported()) << selector.unsupported.join(',').toStdString();

    CardFacts host;
    host.typesKnown = true;
    host.types = {QStringLiteral("Creature")};
    host.attachedCardsKnown = true;
    auto equipment = std::make_shared<CardFacts>();
    equipment->typesKnown = true;
    equipment->types = {QStringLiteral("Artifact"), QStringLiteral("Equipment")};
    host.attachedCardFacts.append(equipment);
    EXPECT_EQ(selector.matches(host), Match::Yes);
}

// Tazri, Stalwart Survivor: `hasAbility Activated.otherAbility` asks whether the card has an activated ability
// besides the granted one, which the card's facts count too (hasActivatedAbility).
TEST(T8_140GrantedAbilitiesTest, HasAbilityOtherActivatedReadsTheCardsFacts)
{
    const ValidSelector selector = ValidSelector::parse("Card.hasAbility Activated.otherAbility");
    EXPECT_TRUE(selector.isSupported()) << selector.unsupported.join(',').toStdString();

    CardFacts card;
    card.activatedAbilitiesKnown = true;
    EXPECT_EQ(selector.matches(card), Match::No);
    card.hasActivatedAbility = true; // the granted one alone is no other ability
    EXPECT_EQ(selector.matches(card), Match::No);
    card.hasOtherActivatedAbility = true;
    EXPECT_EQ(selector.matches(card), Match::Yes);
    card.hasActivatedAbility = false;
    card.hasOtherActivatedAbility = false;
    card.activatedAbilitiesKnown = false;
    EXPECT_EQ(selector.matches(card), Match::Unknown);
}
