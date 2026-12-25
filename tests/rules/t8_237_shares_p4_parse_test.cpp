/** @file t8_237_selector_terms_x_binding_combat_groups_shares_p4_test.cpp
 *  @brief t8-237 part 4: `sharesNameWith` references to exiled-with / remembered cards in `CantBeCast`, and
 *         `sharesCreatureTypeWith ValidGraveyard/ValidLibrary` in trigger valids. Lines are Forge script syntax;
 *         the cards themselves are not copied.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effect_registry.h>

using namespace rules;

namespace
{
QStringList staticReasons(const char *line)
{
    CardFace face;
    return checkStaticLine(face, ScriptAbility::parse(QString::fromLatin1(line)));
}
QStringList triggerReasons(const char *line)
{
    CardFace face;
    return checkTriggerLine(face, ScriptAbility::parse(QString::fromLatin1(line)));
}
} // namespace

TEST(T8_237SharesP4, CantBeCastSharesNameWithExiledReferences)
{
    for (const char *ref :
         {"ExiledWith", "Remembered.ExiledWithSource", "RememberedLKI", "ValidExile Card.ExiledWithSource"}) {
        const QByteArray line =
            QByteArray("Mode$ CantBeCast | ValidCard$ Card.nonLand+sharesNameWith ") + ref + " | Caster$ Opponent";
        EXPECT_EQ(staticReasons(line.constData()).join(";").toStdString(), "") << ref;
    }
}

// Still manual: the server judges no SpellCast trigger valid against a nested zone reference, so the
// ValidGraveyard / ValidLibrary spellings stay refused.
TEST(T8_237SharesP4, SpellCastTriggerZoneReferencesStayManual)
{
    const char *a = "Mode$ SpellCast | ValidCard$ Card.Creature+!sharesCreatureTypeWith ValidLibrary Creature.YouOwn | "
                    "Execute$ TrigDraw";
    EXPECT_NE(triggerReasons(a).join(";").indexOf(QLatin1String("trigger-valid:")), -1);
}
