/** @file effect_remembered_moved_test.cpp
 *  @brief `DB$ Effect` whose `Event$ Moved` replacement line names the remembered card as `ValidCard$`: the
 *  "boon" (PutCounter-on-ETB) idiom and a remembered-subject graveyard redirect. Made-up lines.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/effects/effect_static.h>

using namespace rules;

namespace
{
const QMap<QString, QString> kSvars{
    {"Boon", "Event$ Moved | Origin$ Stack | Destination$ Battlefield | ValidCard$ Creature.IsRemembered | "
             "ReplaceWith$ PutCounter | ReplacementResult$ Updated"},
    {"PutCounter", "DB$ PutCounter | Defined$ ReplacedCard | ETB$ True | CounterType$ P1P1 | CounterNum$ 2"},
    {"Redir", "Event$ Moved | ValidCard$ Card.IsRemembered | Origin$ Stack | Destination$ Graveyard | "
              "ReplaceWith$ MoveExile | ReplacementResult$ Updated"},
    {"MoveExile", "DB$ ChangeZone | Defined$ ReplacedCard | Origin$ Stack | Destination$ Exile"},
};

EffectStaticSpec parse(const QString &replacement)
{
    return EffectStaticSpec::parse(
        ScriptAbility::parse("DB$ Effect | RememberObjects$ Remembered | ReplacementEffects$ " + replacement),
        kSvars);
}
} // namespace

TEST(EffectRememberedMovedTest, BoonCountersIsSupported)
{
    EXPECT_EQ(parse("Boon").reasons, QStringList{}) << parse("Boon").reasons.join(",").toStdString();
}

TEST(EffectRememberedMovedTest, RememberedSubjectRedirectIsSupported)
{
    EXPECT_EQ(parse("Redir").reasons, QStringList{}) << parse("Redir").reasons.join(",").toStdString();
}
