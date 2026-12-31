// A cached checkSupport() verdict is recomputed after an EffectCheck is registered or removed.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/check_context.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
const QString kApi = QStringLiteral("CacheProbeApi");

CardFace probeFace()
{
    return CardScript::parse(QStringLiteral("Name:Test\nManaCost:1\nTypes:Artifact\nA:AB$ CacheProbeApi | Cost$ T\n"))
        .faces[0];
}

bool linkSupported(const CardFace &face)
{
    const FaceSupport s = checkSupport(face);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}

void registerProbe(bool accept)
{
    EffectCheck check;
    check.check = listCheck([accept](const ScriptAbility &, bool) {
        return accept ? QStringList{} : QStringList{QStringLiteral("test:refused")};
    });
    EffectRegistry::instance().add(kApi, check);
}
} // namespace

TEST(SupportCacheGenerationSpecTest, RegisteringACheckRecomputesACachedVerdict)
{
    EffectRegistry::instance().remove(kApi);
    const CardFace face = probeFace();
    EXPECT_FALSE(linkSupported(face));
    EXPECT_FALSE(linkSupported(face)); // served from the cache

    registerProbe(true);
    EXPECT_TRUE(linkSupported(face));

    EffectRegistry::instance().remove(kApi);
    EXPECT_FALSE(linkSupported(face));
}

TEST(SupportCacheGenerationSpecTest, ReplacingACheckRecomputesACachedVerdict)
{
    const CardFace face = probeFace();
    registerProbe(true);
    EXPECT_TRUE(linkSupported(face));
    EXPECT_TRUE(linkSupported(face));

    registerProbe(false);
    EXPECT_FALSE(linkSupported(face));
    EffectRegistry::instance().remove(kApi);
}

TEST(SupportCacheGenerationSpecTest, GenerationBumpsOnAddAndRemove)
{
    const quint64 start = EffectRegistry::instance().generation();
    registerProbe(true);
    const quint64 afterAdd = EffectRegistry::instance().generation();
    EXPECT_GT(afterAdd, start);
    EffectRegistry::instance().remove(kApi);
    EXPECT_GT(EffectRegistry::instance().generation(), afterAdd);
}
