// The process-wide caches of the rules library (parsed specs, memory use, the effect registry) are read and
// filled from several game threads at once. Scripts are made-up cards.
//
// The deterministic tests read a cache entry after the cache replaced or freed it. The build is a Debug build, whose
// heap fills freed memory, so a dangling read shows up as a wrong value rather than passing by luck. The stress tests
// run the caches from several threads; a data race there is not certain to fail, so they are a smoke test, not proof.

#include <QStringList>
#include <atomic>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/check_context.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/memory_spec.h>
#include <libcockatrice/rules/parsed_specs.h>
#include <libcockatrice/rules/script_support.h>
#include <memory>
#include <thread>
#include <vector>

using namespace rules;

namespace
{
CardFace faceOf(const QString &body, const QString &name = QStringLiteral("Test"))
{
    const QString text = QStringLiteral("Name:%1\nManaCost:1\nTypes:Creature Bear\nPT:1/1\n").arg(name) + body;
    return CardScript::parse(text).faces[0];
}

const QString kTriggerFace = QStringLiteral(
    "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigDraw\n"
    "SVar:TrigDraw:DB$ Draw | Defined$ You | NumCards$ 1\n");

// A writer of the test-only API below, and a trigger that reads what it remembered.
const QString kMemoryFace = QStringLiteral("A:AB$ TestMemoryWriter4650 | Cost$ T | RememberObjects$ Self\n"
                                           "T:Mode$ Phase | Phase$ Upkeep | Execute$ TrigDraw\n"
                                           "SVar:TrigDraw:DB$ Draw | Defined$ Remembered | NumCards$ 1\n");

EffectCheck markedCheck(bool changesHand, bool changesBoard)
{
    EffectCheck check;
    check.check = listCheck([](const ScriptAbility &, bool) { return QStringList{}; });
    check.changesHand = changesHand;
    check.changesBoard = changesBoard;
    return check;
}
} // namespace

// parsedSpecs() handed out a reference into the face's cache. When the face changes and the cache is rebuilt, the
// old specs were freed while the caller still held the reference.
TEST(RulesCacheConcurrencyTest, ParsedSpecsSnapshotOutlivesARebuild)
{
    CardFace face = faceOf(kTriggerFace);
    const auto &first = parsedSpecs(face);
    const auto firstTriggers = [&first] { return first->triggers.size(); };
    ASSERT_EQ(firstTriggers(), 1);

    face.triggers.append(face.triggers.first()); // the cache no longer matches: the next read rebuilds it
    EXPECT_EQ(parsedSpecs(face)->triggers.size(), 2);
    EXPECT_EQ(firstTriggers(), 1) << "the specs read before the rebuild must still be readable";
}

// cachedTriggerSpec() and sparse cached*Static() return aliasing shared_ptrs that pin the backing ParsedSpecs across
// rebuilds, and return non-null immortal pointers for empty sparse tables (#4650, #4654).
TEST(RulesCacheConcurrencyTest, CachedSpecHandlesOutliveARebuild)
{
    CardFace face = faceOf(kTriggerFace + QStringLiteral("S:Mode$ CantAttack | ValidCard$ Creature.YouCtrl\n"));
    const std::shared_ptr<const TriggerSpec> trigger = cachedTriggerSpec(face, face.triggers.first());
    const std::shared_ptr<const CombatRestriction> restriction = cachedCombatRestriction(face, face.statics.first());
    const std::shared_ptr<const NameStatic> emptyName = cachedNameStatic(face, face.statics.first());
    ASSERT_EQ(trigger->event, TriggerSpec::Event::Entered);
    ASSERT_EQ(restriction->kind, CombatRestriction::CantAttack);
    ASSERT_NE(emptyName, nullptr);
    EXPECT_FALSE(emptyName->present);

    face.triggers[0] = ScriptAbility::parse(QStringLiteral("Mode$ Phase | Phase$ Upkeep | Execute$ TrigDraw"));
    face.statics[0] = ScriptAbility::parse(QStringLiteral("Mode$ CantBlock | ValidCard$ Creature.YouCtrl"));
    EXPECT_EQ(cachedTriggerSpec(face, face.triggers.first())->event, TriggerSpec::Event::Phase);
    EXPECT_EQ(cachedCombatRestriction(face, face.statics.first())->kind, CombatRestriction::CantBlock);
    EXPECT_EQ(trigger->event, TriggerSpec::Event::Entered)
        << "the trigger handle read before the rebuild must stay valid";
    EXPECT_EQ(restriction->kind, CombatRestriction::CantAttack)
        << "the sparse static handle read before the rebuild must stay valid";
}

// The pointer find() returns used to point into the hash itself, so a later add() that grew the hash moved the entry
// and left the pointer dangling.
TEST(RulesCacheConcurrencyTest, EffectRegistryFindSurvivesGrowth)
{
    EffectRegistry &registry = EffectRegistry::instance();
    registry.add(QStringLiteral("TestStable4650"), markedCheck(false, true));
    const EffectCheck *found = registry.find(QStringLiteral("TestStable4650"));
    ASSERT_NE(found, nullptr);

    QStringList added;
    const qsizetype before = registry.apis().size();
    for (qsizetype i = 0; i < 4 * before + 64; ++i) {
        added.append(QStringLiteral("TestGrow4650_%1").arg(i));
        registry.add(added.last(), markedCheck(true, false));
    }
    EXPECT_FALSE(found->changesHand);
    EXPECT_TRUE(found->changesBoard);
    EXPECT_EQ(registry.find(QStringLiteral("TestStable4650")), found);

    for (const QString &api : added) {
        registry.remove(api);
    }
    registry.remove(QStringLiteral("TestStable4650"));
    EXPECT_EQ(registry.find(QStringLiteral("TestStable4650")), nullptr);
    EXPECT_TRUE(found->changesBoard) << "a removed check stays readable through a pointer handed out earlier";
}

// memoryUseOf kept every face it was asked about, for the life of the process. Its answer now lives on the face
//, so it goes when the face does.
TEST(RulesCacheConcurrencyTest, MemoryUseLivesOnTheFace)
{
    std::weak_ptr<const CachedMemoryUse> kept;
    {
        const CardFace face = faceOf(kTriggerFace, QStringLiteral("Probe 4676"));
        memoryUseOf(face);
        kept = face.specCache.memory;
        ASSERT_FALSE(kept.expired());
    }
    EXPECT_TRUE(kept.expired()) << "nothing outside the face keeps the answer";
}

// memoryUseOf ignored EffectRegistry::generation(): once a writer was judged manual, registering its API later left
// the old answer in place (checkSupport's own cache already followed the generation).
TEST(RulesCacheConcurrencyTest, MemoryUseFollowsTheRegistryGeneration)
{
    EffectRegistry &registry = EffectRegistry::instance();
    registry.remove(QStringLiteral("TestMemoryWriter4650"));
    const CardFace face = faceOf(kMemoryFace, QStringLiteral("Memory Writer 4650"));

    const MemoryUse unknown = memoryUseOf(face);
    ASSERT_TRUE(unknown.persistsRemembered);
    ASSERT_TRUE(unknown.writerUnsupported) << "an API nobody registered is not automated";

    registry.add(QStringLiteral("TestMemoryWriter4650"), markedCheck(false, false));
    EXPECT_FALSE(memoryUseOf(face).writerUnsupported) << "the writer's API is registered now";

    registry.remove(QStringLiteral("TestMemoryWriter4650"));
    EXPECT_TRUE(memoryUseOf(face).writerUnsupported);
}

// Several threads read the same faces' parsed specs, support and memory use while new faces fill the caches.
TEST(RulesCacheConcurrencyTest, CachesHoldUpUnderSeveralThreads)
{
    std::vector<CardFace> shared;
    for (int i = 0; i < 16; ++i) {
        shared.push_back(faceOf(i % 2 ? kTriggerFace : kMemoryFace, QStringLiteral("Shared %1").arg(i)));
    }
    std::atomic<int> wrong{0};
    std::vector<std::thread> threads;
    for (int t = 0; t < 8; ++t) {
        threads.emplace_back([&shared, &wrong, t] {
            for (int round = 0; round < 200; ++round) {
                for (const CardFace &face : shared) {
                    if (parsedSpecs(face)->triggers.size() != face.triggers.size()) {
                        ++wrong;
                    }
                    checkSupport(face);
                    memoryUseOf(face);
                    if (cachedTriggerSpec(face, face.triggers.first())->event == TriggerSpec::Event::None) {
                        ++wrong;
                    }
                }
                // A face of this thread only, so the caches keep taking new entries.
                const CardFace own = faceOf(kTriggerFace, QStringLiteral("Own %1 %2").arg(t).arg(round));
                if (parsedSpecs(own)->triggers.size() != 1) {
                    ++wrong;
                }
                memoryUseOf(own);
            }
        });
    }
    for (std::thread &thread : threads) {
        thread.join();
    }
    EXPECT_EQ(wrong.load(), 0);
}

// One thread registers and removes checks while others look checks up and read them.
TEST(RulesCacheConcurrencyTest, EffectRegistryHoldsUpUnderSeveralThreads)
{
    EffectRegistry &registry = EffectRegistry::instance();
    std::atomic<bool> stop{false};
    std::atomic<int> wrong{0};
    std::vector<std::thread> readers;
    for (int t = 0; t < 6; ++t) {
        readers.emplace_back([&registry, &stop, &wrong] {
            while (!stop.load()) {
                const EffectCheck *draw = registry.find(QStringLiteral("Draw"));
                const EffectCheck *churn = registry.find(QStringLiteral("TestChurn4650_3"));
                if (churn && (churn->changesHand || !churn->changesBoard)) {
                    ++wrong;
                }
                if (registry.apis().isEmpty()) {
                    ++wrong;
                }
                (void)draw;
            }
        });
    }
    for (int round = 0; round < 300; ++round) {
        for (int i = 0; i < 40; ++i) {
            registry.add(QStringLiteral("TestChurn4650_%1").arg(i), markedCheck(false, true));
        }
        for (int i = 0; i < 40; ++i) {
            registry.remove(QStringLiteral("TestChurn4650_%1").arg(i));
        }
    }
    stop.store(true);
    for (std::thread &thread : readers) {
        thread.join();
    }
    EXPECT_EQ(wrong.load(), 0);
}
