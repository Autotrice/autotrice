/** @file train_t8_457_choice_zones_and_choice_lists_test.cpp
 *  @brief Rules-level checks for the choice-zone and choice-list forms of T8-457: `CopyPermanent | Choices$`
 *         (with a Defined$ set or a SaddledThisTurn pick), `Manifest | Choices$ | ChoiceZone$ Hand` and
 *         `Cloak | Choices$`. Scripts are in Forge syntax.
 *  @ingroup Tests
 */

#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/script_support.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{
QStringList reasons(const QString &line)
{
    return rules::checkAbilityLink(rules::ScriptAbility::parse(line));
}
} // namespace

TEST(T8_457ChoiceZones, CopyPermanentChoicesWithSaddledPick)
{
    EXPECT_EQ(reasons("DB$ CopyPermanent | Choices$ Creature.nonLegendary+SaddledThisTurn | TokenTapped$ True | "
                      "TokenAttacking$ True | AtEOT$ Sacrifice"),
              QStringList{});
}

TEST(T8_457ChoiceZones, CopyPermanentChoicesAmongADefinedSet)
{
    EXPECT_EQ(reasons("DB$ CopyPermanent | Defined$ TriggeredSpellAbilityTargets | Choices$ Card | NonLegendary$ True"),
              QStringList{});
}

TEST(T8_457ChoiceZones, ManifestAndCloakChoicesFromHand)
{
    EXPECT_EQ(reasons("AB$ Manifest | Cost$ T | Choices$ Card.YouCtrl | ChoiceZone$ Hand"), QStringList{});
    EXPECT_EQ(reasons("DB$ Cloak | Choices$ Card.YouCtrl"), QStringList{});
}

TEST(T8_457ChoiceZones, OtherChoiceFormsStayManual)
{
    EXPECT_FALSE(reasons("DB$ Manifest | Choices$ Card.OppCtrl | ChoiceZone$ Hand").isEmpty());
    EXPECT_FALSE(reasons("DB$ Cloak | Choices$ Card.YouCtrl | Defined$ Self").isEmpty());
}
