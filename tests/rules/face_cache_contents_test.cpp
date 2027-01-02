// The per-face caches (parsed specs, support, memory use) must follow any edit of the face, not only a change in
// how many lines it has. A text-changing or copy effect can rewrite one line in place and keep every count. Scripts
// are made-up cards.

#include <QDirIterator>
#include <QFile>
#include <QRegularExpression>
#include <functional>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/check_context.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/memory_spec.h>
#include <libcockatrice/rules/parsed_specs.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_spec.h>
#include <utility>
#include <vector>

using namespace rules;

#ifndef COCKATRICE_SOURCE_DIR
#define COCKATRICE_SOURCE_DIR "."
#endif

namespace
{
CardFace faceOf(const QString &body)
{
    const QString text = QStringLiteral("Name:Cache Test 4676\nManaCost:1\nTypes:Creature Bear\nPT:1/1\n") + body;
    return CardScript::parse(text).faces[0];
}

EffectCheck plainCheck()
{
    EffectCheck check;
    check.check = listCheck([](const ScriptAbility &, bool) { return QStringList{}; });
    return check;
}

/// Registers @p api for the life of the test.
struct RegisteredApi
{
    QString api;
    explicit RegisteredApi(QString name) : api(std::move(name))
    {
        EffectRegistry::instance().add(api, plainCheck());
    }
    ~RegisteredApi()
    {
        EffectRegistry::instance().remove(api);
    }
};

const QString kEntersTrigger = QStringLiteral(
    "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigDraw\n"
    "SVar:TrigDraw:DB$ Draw | Defined$ You | NumCards$ 1\n");
} // namespace

// specsMatchFace compared the number of lines only, so a trigger line rewritten in place kept its old parsed spec.
TEST(FaceCacheContentsTest, ParsedSpecsFollowATriggerLineRewrite)
{
    CardFace face = faceOf(kEntersTrigger);
    ASSERT_EQ(parsedSpecs(face)->triggers.size(), 1);
    ASSERT_EQ(parsedSpecs(face)->triggers.first().event, TriggerSpec::Event::Entered);

    face.triggers[0] = ScriptAbility::parse(QStringLiteral("Mode$ Phase | Phase$ Upkeep | Execute$ TrigDraw"));
    ASSERT_EQ(face.triggers.size(), 1) << "the rewrite keeps every count";
    EXPECT_EQ(parsedSpecs(face)->triggers.first().event, TriggerSpec::Event::Phase);
    EXPECT_EQ(cachedTriggerSpec(face, face.triggers.first())->event, TriggerSpec::Event::Phase);
}

// An SVar holds the rest of a line's chain: the same line parses differently once the SVar is rewritten.
TEST(FaceCacheContentsTest, ParsedSpecsFollowAnSVarOnlyRewrite)
{
    CardFace face = faceOf(QStringLiteral("S:Mode$ Continuous | Affected$ Card.Self | AddPower$ X\n"
                                          "SVar:X:Number$1\n"));
    const auto before = parsedSpecs(face);
    ASSERT_EQ(before->ptStatics.size(), 1);

    face.svars[QStringLiteral("X")] = QStringLiteral("Number$2");
    const auto after = parsedSpecs(face);
    EXPECT_NE(after, before) << "specs made before the SVar changed are stale";
    EXPECT_EQ(after->source.svars.value(QStringLiteral("X")), QStringLiteral("Number$2"));
}

// A static that grants an ability names an SVar, so the kept grant follows the SVar.
TEST(FaceCacheContentsTest, AbilityGrantFollowsAnSVarOnlyRewrite)
{
    CardFace face = faceOf(QStringLiteral("S:Mode$ Continuous | Affected$ Land.YouCtrl | AddAbility$ Granted\n"
                                          "SVar:Granted:AB$ Mana | Cost$ T | Produced$ Any\n"));
    ASSERT_EQ(face.statics.size(), 1);
    EXPECT_EQ(cachedAbilityGrant(face, face.statics.first())->manaAbilities, QStringList{QStringLiteral("Granted")});

    face.svars[QStringLiteral("Granted")] = QStringLiteral("AB$ TestUnknownGrant4892 | Cost$ T");
    const std::shared_ptr<const AbilityGrant> after = cachedAbilityGrant(face, face.statics.first());
    EXPECT_TRUE(after->present);
    EXPECT_TRUE(after->manaAbilities.isEmpty());
    EXPECT_FALSE(after->supported());
}

TEST(FaceCacheContentsTest, ParsedSpecsFollowTheRegistryGeneration)
{
    const CardFace face = faceOf(kEntersTrigger);
    const auto before = parsedSpecs(face);
    ASSERT_EQ(parsedSpecs(face), before);
    const RegisteredApi added(QStringLiteral("TestSpecsGeneration4676"));
    EXPECT_NE(parsedSpecs(face), before) << "a registration may change how a line parses";
}

TEST(FaceCacheContentsTest, SupportFollowsATriggerLineRewrite)
{
    const RegisteredApi known(QStringLiteral("TestTriggerDraw4676"));
    CardFace face = faceOf(kEntersTrigger);
    face.svars[QStringLiteral("TrigOther")] = QStringLiteral("DB$ TestUnknownTrigger4676");
    const FaceSupport before = checkSupport(face);
    ASSERT_EQ(before.abilities.size(), 1);
    ASSERT_TRUE(before.abilities.first().supported)
        << before.abilities.first().reasons.join(QLatin1Char(',')).toStdString();

    face.triggers[0] = ScriptAbility::parse(QStringLiteral(
        "Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigOther"));
    const FaceSupport after = checkSupport(face);
    ASSERT_EQ(after.abilities.size(), 1);
    EXPECT_FALSE(after.abilities.first().supported) << "nobody registered TestUnknownTrigger4676";
}

// CachedFaceSupport::matches compared counts and some strings, not the lines' contents.
TEST(FaceCacheContentsTest, SupportFollowsAnAbilityLineRewrite)
{
    const RegisteredApi known(QStringLiteral("TestKnown4676"));
    CardFace face = faceOf(QStringLiteral("A:AB$ TestKnown4676 | Cost$ T\n"));
    const FaceSupport before = checkSupport(face);
    ASSERT_EQ(before.abilities.size(), 1);
    ASSERT_TRUE(before.abilities.first().supported)
        << before.abilities.first().reasons.join(QLatin1Char(',')).toStdString();

    face.abilities[0] = ScriptAbility::parse(QStringLiteral("AB$ TestUnknown4676 | Cost$ T"));
    const FaceSupport after = checkSupport(face);
    ASSERT_EQ(after.abilities.size(), 1);
    EXPECT_EQ(after.abilities.first().api, QStringLiteral("TestUnknown4676"));
    EXPECT_FALSE(after.abilities.first().supported) << "nobody registered TestUnknown4676";
}

// No check reads `SPECIALIZE:` today, so no answer differs yet; the verdict still has to be the one made for this face,
// so a check that does read it later is not served a verdict made for the other colour.
TEST(FaceCacheContentsTest, SupportIsRemadeWhenSpecializeColorChanges)
{
    CardFace face = faceOf(kEntersTrigger);
    checkSupport(face);
    const auto kept = face.specCache.support;
    ASSERT_TRUE(kept);
    checkSupport(face);
    ASSERT_EQ(face.specCache.support, kept) << "an unchanged face is served from its cache";

    face.specializeColor = QStringLiteral("BLUE");
    checkSupport(face);
    EXPECT_NE(face.specCache.support, kept) << "the verdict made before SPECIALIZE: changed is stale";
}

// memoryUseOf keyed a process-wide hash on a serialization of the face. Its answer now lives on the face; it still has
// to follow a line rewritten in place.
TEST(FaceCacheContentsTest, MemoryUseFollowsALineRewrite)
{
    const RegisteredApi writer(QStringLiteral("TestMemoryWriter4676"));
    CardFace face = faceOf(QStringLiteral("A:AB$ TestMemoryWriter4676 | Cost$ T | RememberObjects$ Self\n"
                                          "T:Mode$ Phase | Phase$ Upkeep | Execute$ TrigDraw\n"
                                          "SVar:TrigDraw:DB$ Draw | Defined$ Remembered | NumCards$ 1\n"));
    ASSERT_TRUE(memoryUseOf(face).persistsRemembered);
    ASSERT_TRUE(face.specCache.memory) << "the answer is kept on the face";

    face.abilities[0] = ScriptAbility::parse(QStringLiteral("AB$ TestMemoryWriter4676 | Cost$ T"));
    EXPECT_FALSE(memoryUseOf(face).persistsRemembered) << "nothing remembers any more";
}

TEST(FaceCacheContentsTest, MemoryUseFollowsATriggerLineRewrite)
{
    const RegisteredApi writer(QStringLiteral("TestMemoryWriter4676"));
    CardFace face = faceOf(QStringLiteral("A:AB$ TestMemoryWriter4676 | Cost$ T | RememberObjects$ Self\n"
                                          "T:Mode$ Phase | Phase$ Upkeep | Execute$ TrigDraw\n"
                                          "SVar:TrigDraw:DB$ Draw | Defined$ Remembered | NumCards$ 1\n"
                                          "SVar:TrigPlain:DB$ Draw | Defined$ You | NumCards$ 1\n"));
    ASSERT_TRUE(memoryUseOf(face).persistsRemembered);

    face.triggers[0] = ScriptAbility::parse(QStringLiteral("Mode$ Phase | Phase$ Upkeep | Execute$ TrigPlain"));
    EXPECT_FALSE(memoryUseOf(face).persistsRemembered) << "nothing reads the memory any more";
}

// A copy of a face shares the answers, so a temporary copy does not work them out again; once it is edited it makes
// its own and leaves the original's alone.
TEST(FaceCacheContentsTest, ACopySharesAnswersUntilItIsEdited)
{
    const CardFace face = faceOf(kEntersTrigger);
    const auto specs = parsedSpecs(face);
    checkSupport(face);
    memoryUseOf(face);
    CardFace copy = face;
    EXPECT_EQ(parsedSpecs(copy), specs);
    EXPECT_EQ(copy.specCache.support, face.specCache.support);
    EXPECT_EQ(copy.specCache.memory, face.specCache.memory);
    EXPECT_FALSE(specs->source.specCache.parsed) << "an entry holds no older entries";

    copy.triggers[0] = ScriptAbility::parse(QStringLiteral("Mode$ Phase | Phase$ Upkeep | Execute$ TrigDraw"));
    EXPECT_EQ(parsedSpecs(copy)->triggers.first().event, TriggerSpec::Event::Phase);
    checkSupport(copy);
    EXPECT_NE(copy.specCache.support, face.specCache.support);
    EXPECT_EQ(parsedSpecs(face), specs);
}

// sameFaceContent is what every per-face cache asks (and the server's caches of derived faces). Each field of CardFace
// must count: one it forgot would leave an edit of that field unseen.
// sameFaceContent and ScriptAbility's == stop compiling when a member is added; give the new member an edit here.
TEST(SameFaceContentTest, EveryFieldCounts)
{
    const CardFace base =
        faceOf(kEntersTrigger + QStringLiteral("A:AB$ Draw | Cost$ T | NumCards$ 1\n"
                                               "S:Mode$ Continuous | Affected$ Card.Self | AddPower$ 1\n"
                                               "R:Event$ Moved | ValidCard$ Card.Self | Layer$ Other\n"
                                               "K:Flying\n"));
    ASSERT_TRUE(sameFaceContent(base, base));
    ASSERT_TRUE(sameFaceContent(base, CardFace(base)));

    const std::vector<std::pair<const char *, std::function<void(CardFace &)>>> edits = {
        {"name", [](CardFace &f) { f.name += QLatin1Char('x'); }},
        {"manaCost", [](CardFace &f) { f.manaCost = QStringLiteral("2"); }},
        {"types", [](CardFace &f) { f.types = QStringLiteral("Creature Elf"); }},
        {"pt", [](CardFace &f) { f.pt = QStringLiteral("2/2"); }},
        {"loyalty", [](CardFace &f) { f.loyalty = QStringLiteral("3"); }},
        {"colors", [](CardFace &f) { f.colors = QStringLiteral("blue"); }},
        {"oracle", [](CardFace &f) { f.oracle = QStringLiteral("Other text."); }},
        {"copyFaceFrom", [](CardFace &f) { f.copyFaceFrom = QStringLiteral("Other Card"); }},
        {"prepareSpell", [](CardFace &f) { f.prepareSpell = !f.prepareSpell; }},
        {"specializeColor", [](CardFace &f) { f.specializeColor = QStringLiteral("RED"); }},
        {"keywords", [](CardFace &f) { f.keywords[0] = QStringLiteral("Reach"); }},
        {"abilities kind", [](CardFace &f) { f.abilities[0].kind = QStringLiteral("SP"); }},
        {"abilities api", [](CardFace &f) { f.abilities[0].api = QStringLiteral("Mill"); }},
        {"abilities params", [](CardFace &f) { f.abilities[0].params[0].second = QStringLiteral("Q"); }},
        {"triggers", [](CardFace &f) { f.triggers[0].params.last().second = QStringLiteral("TrigOther"); }},
        {"statics", [](CardFace &f) { f.statics[0].params.last().second = QStringLiteral("2"); }},
        {"replacements", [](CardFace &f) { f.replacements[0].api = QStringLiteral("Destroy"); }},
        {"svars", [](CardFace &f) { f.svars[QStringLiteral("TrigDraw")] += QLatin1Char(' '); }},
        {"unknownKeys", [](CardFace &f) { f.unknownKeys.append(QStringLiteral("Mystery")); }},
    };
    for (const auto &[field, edit] : edits) {
        CardFace changed = base;
        edit(changed);
        EXPECT_FALSE(sameFaceContent(base, changed)) << field;
        EXPECT_FALSE(sameFaceContent(changed, base)) << field;
    }

    CardFace cached = base;
    cached.specCache.parsed = parsedSpecs(base);
    EXPECT_TRUE(sameFaceContent(base, cached)) << "the caches are not contents";

    const CardFace copied = copyFaceContent(cached);
    EXPECT_TRUE(sameFaceContent(base, copied));
    EXPECT_FALSE(copied.specCache.parsed) << "copyFaceContent must leave specCache empty";
}

// #4654: the sparse ParsedSpecs caches rebuild when a static line is rewritten in place (same statics count).
TEST(SameFaceContentTest, SparseStaticCachesRebuildOnInPlaceEdit)
{
    CardFace face =
        faceOf(QStringLiteral("S:Mode$ Continuous | Affected$ Creature | AffectedDefined$ Self | SetName$ Alpha\n"
                              "S:Mode$ Continuous | Affected$ Creature | RemoveKeyword$ Flying\n"
                              "S:Mode$ Continuous | Affected$ Creature | Goad$ True\n"
                              "S:Mode$ Continuous | Affected$ Creature | AddColor$ Red\n"
                              "S:Mode$ CantAttack | ValidCard$ Creature.YouCtrl\n"
                              "S:Mode$ CantDraw | ValidPlayer$ Opponent\n"
                              "S:Mode$ CantCrew | ValidCard$ Creature.YouCtrl\n"
                              "S:Mode$ CantTransform | ValidCard$ Creature.YouCtrl\n"));
    EXPECT_EQ(cachedNameStatic(face, face.statics[0])->name, QStringLiteral("Alpha"));
    EXPECT_EQ(cachedKeywordRemoval(face, face.statics[1])->keywords, QStringList{QStringLiteral("Flying")});
    EXPECT_TRUE(cachedGoadStatic(face, face.statics[2])->supported());
    EXPECT_EQ(cachedAddColorStatic(face, face.statics[3])->colors, QStringList{QStringLiteral("Red")});
    EXPECT_EQ(cachedCombatRestriction(face, face.statics[4])->kind, CombatRestriction::CantAttack);
    EXPECT_EQ(cachedCombatRestriction(face, face.statics[4], false)->kind, CombatRestriction::CantAttack);
    EXPECT_EQ(cachedCantDrawStatic(face, face.statics[5])->who, ValidSelector::PlayerWord::Opponent);
    EXPECT_TRUE(cachedCantCrewStatic(face, face.statics[6])->present);
    EXPECT_TRUE(cachedCantTransformStatic(face, face.statics[7])->present);

    face.statics[0] = ScriptAbility::parse(
        QStringLiteral("Mode$ Continuous | Affected$ Creature | AffectedDefined$ Self | SetName$ Beta"));
    face.statics[1] =
        ScriptAbility::parse(QStringLiteral("Mode$ Continuous | Affected$ Creature | RemoveKeyword$ Trample"));
    face.statics[3] = ScriptAbility::parse(QStringLiteral("Mode$ Continuous | Affected$ Creature | AddColor$ Blue"));
    face.statics[5] = ScriptAbility::parse(QStringLiteral("Mode$ CantDraw | ValidPlayer$ You"));

    EXPECT_EQ(cachedNameStatic(face, face.statics[0])->name, QStringLiteral("Beta"));
    EXPECT_EQ(cachedKeywordRemoval(face, face.statics[1])->keywords, QStringList{QStringLiteral("Trample")});
    EXPECT_EQ(cachedAddColorStatic(face, face.statics[3])->colors, QStringList{QStringLiteral("Blue")});
    EXPECT_EQ(cachedCantDrawStatic(face, face.statics[5])->who, ValidSelector::PlayerWord::You);
}

// #4647: cachedHasNonManaTapAbility and cachedAbilityCost rebuild when face.abilities is edited in place.
TEST(SameFaceContentTest, AbilityCostCacheRebuildsOnInPlaceEdit)
{
    CardFace face = faceOf(QStringLiteral("A:AB$ Mana | Cost$ T PayEnergy<2> | Produced$ G\n"
                                          "A:AB$ Draw | Cost$ 1 | NumCards$ 1\n"));
    EXPECT_FALSE(cachedHasNonManaTapAbility(face));
    const std::shared_ptr<const Cost> manaCost = cachedAbilityCost(face, face.abilities[0]);
    EXPECT_TRUE(manaCost->tap);
    ASSERT_EQ(manaCost->parts.size(), 1);
    EXPECT_EQ(manaCost->parts[0].kind, QStringLiteral("PayEnergy"));
    EXPECT_EQ(manaCost->parts[0].amount, 2);
    EXPECT_FALSE(cachedAbilityCost(face, face.abilities[1])->tap);

    face.abilities[1] = ScriptAbility::parse(QStringLiteral("AB$ Draw | Cost$ T | NumCards$ 1"));
    EXPECT_TRUE(cachedHasNonManaTapAbility(face));
    EXPECT_TRUE(cachedAbilityCost(face, face.abilities[1])->tap);

    face.abilities[0] = ScriptAbility::parse(QStringLiteral("AB$ Mana | Cost$ T | Produced$ G"));
    EXPECT_TRUE(cachedAbilityCost(face, face.abilities[0])->parts.isEmpty());
}

// The server keeps faces it derives (a prototype, a granted ability added, a text box stripped or exchanged) in caches
// keyed by the face's address: the maps of DerivedFaceStore. Another face can be at that address later, or the face can
// be edited, so every user of such a map must ask sameFace (rules::sameFaceContent) on a hit. Their own field lists had
// missed `SPECIALIZE:`, and the exchanged face's had missed most fields and compared svars by count.
TEST(SameFaceContentTest, ServerFaceCachesAskSameFace)
{
    const QString root =
        QStringLiteral(COCKATRICE_SOURCE_DIR) + QStringLiteral("/libcockatrice_network/libcockatrice/network/server");
    // A map keyed by a face's address, and the name it is declared under.
    const QRegularExpression keyedByFace(
        QStringLiteral(R"((?:map|QHash|QMap)<\s*(?:std::pair<\s*)?const (?:rules::)?CardFace\s*\*[^;]*>\s+(\w+);)"));
    int caches = 0;
    QDirIterator it(root, {QStringLiteral("*.cpp"), QStringLiteral("*.h")}, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString path = it.next();
        QFile file(path);
        ASSERT_TRUE(file.open(QIODevice::ReadOnly | QIODevice::Text)) << path.toStdString();
        const QString text = QString::fromUtf8(file.readAll());
        for (auto match = keyedByFace.globalMatch(text); match.hasNext();) {
            const auto m = match.next();
            // A function's own `cache` is used where it is declared; a store's member where the store is asked for it.
            const QString name = m.captured(1);
            const QRegularExpression use(name == QStringLiteral("cache")
                                             ? QRegularExpression::escape(m.captured(0))
                                             : QStringLiteral(R"(derivedFacesOf\(library\)\.%1\b)").arg(name));
            int uses = 0;
            for (auto at = use.globalMatch(text); at.hasNext();) {
                const auto u = at.next();
                ++uses;
                const qsizetype end = text.indexOf(QStringLiteral("\n}\n"), u.capturedEnd());
                const QString body = text.mid(u.capturedEnd(), end - u.capturedEnd());
                const qsizetype line = text.left(u.capturedStart()).count(QLatin1Char('\n')) + 1;
                EXPECT_TRUE(body.contains(QStringLiteral("sameFace("))) << path.toStdString() << ":" << line;
            }
            EXPECT_GT(uses, 0) << path.toStdString() << ": no use of " << name.toStdString() << " found";
            ++caches;
        }
        if (path.endsWith(QStringLiteral("server_rules_support.cpp"))) {
            const qsizetype at = text.indexOf(QStringLiteral("bool sameFace(const rules::CardFace &kept"));
            ASSERT_GE(at, 0);
            EXPECT_TRUE(text.mid(at, text.indexOf(QStringLiteral("\n}\n"), at) - at)
                            .contains(QStringLiteral("rules::sameFaceContent(")))
                << "sameFace must compare every field";
        }
    }
    EXPECT_GE(caches, 4) << "the guard no longer finds the caches it checks";
}
