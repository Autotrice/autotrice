// T6U-REPLACEMENT: replacement events and bodies that no Plan 5 group owned. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
const QMap<QString, QString> kSvars{
    {"RepMana", "Event$ ProduceMana | ActiveZones$ Command | ValidActivator$ You | ValidCard$ Land.YouCtrl | "
                "ReplaceWith$ ProduceU"},
    {"ProduceU", "DB$ ReplaceMana | ReplaceType$ U"},
    {"RepChosen", "Event$ ProduceMana | ActiveZones$ Command | ValidCard$ Land | ReplaceWith$ ProduceChosen"},
    {"ProduceChosen", "DB$ ReplaceMana | ReplaceColor$ Chosen"},
};

EffectStaticSpec effect(const QString &link)
{
    return EffectStaticSpec::parse(ScriptAbility::parse(link), kSvars);
}
} // namespace

TEST(T6uReplacement, EffectHeldManaProduceBodyIsKept)
{
    // Deep Water: "if you tap a land you control for mana, it produces {U} instead of any other type."
    const EffectStaticSpec spec = effect("DB$ Effect | ReplacementEffects$ RepMana");
    EXPECT_TRUE(spec.supported()) << spec.reasons.join(", ").toStdString();
    EXPECT_EQ(spec.replacements, QStringList{"RepMana"});
}

TEST(T6uReplacement, EffectHeldManaProduceChoiceStaysManual)
{
    // Hall of Gemstone: ReplaceColor$ Chosen - the server does not ask which colour.
    const EffectStaticSpec spec = effect("DB$ Effect | ReplacementEffects$ RepChosen");
    EXPECT_FALSE(spec.supported());
    // #2393 labels a refused body by its API (ReplaceMana) rather than its SVar name.
    EXPECT_TRUE(spec.reasons.contains("replacement:ProduceMana.ReplaceMana")) << spec.reasons.join(", ").toStdString();
}

TEST(T6uReplacement, EffectHeldManaProduceLineReachesCheckSupport)
{
    CardFace face = CardScript::parse(QStringLiteral("Name:Test\nManaCost:U\nTypes:Enchantment\n"
                                                     "A:AB$ Effect | Cost$ U | ReplacementEffects$ RepMana\n"))
                        .faces[0];
    for (auto it = kSvars.cbegin(); it != kSvars.cend(); ++it) {
        face.svars.insert(it.key(), it.value());
    }
    const FaceSupport s = checkSupport(face);
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_TRUE(s.abilities[0].supported) << s.abilities[0].reasons.join(", ").toStdString();
}
