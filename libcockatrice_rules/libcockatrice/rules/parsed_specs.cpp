#include "parsed_specs.h"

#include <QMutex>
#include <QMutexLocker>

namespace rules
{

namespace
{
QMutex &cacheMutex()
{
    static QMutex mutex;
    return mutex;
}

/// Index of @p line within @p list when it is one of its elements (same address), else -1.
int indexIn(const QList<ScriptAbility> &list, const ScriptAbility &line)
{
    if (list.isEmpty() || &line < list.constData() || &line >= list.constData() + list.size()) {
        return -1;
    }
    return int(&line - list.constData());
}

/// Index of @p line within @p list by pointer identity first, then by exact value match (handles copies made by
/// helpers like liveStaticsOf).
int indexInOrEqual(const QList<ScriptAbility> &list, const ScriptAbility &line)
{
    if (const int direct = indexIn(list, line); direct >= 0) {
        return direct;
    }
    for (int i = 0; i < list.size(); ++i) {
        const ScriptAbility &entry = list.at(i);
        if (entry.kind == line.kind && entry.api == line.api && entry.params == line.params) {
            return i;
        }
    }
    return -1;
}
} // namespace

const ParsedSpecs &parsedSpecs(const CardFace &face)
{
    QMutexLocker locker(&cacheMutex());
    std::shared_ptr<const ParsedSpecs> &slot = face.specCache.parsed;
    if (!slot || slot->triggers.size() != face.triggers.size() ||
        slot->replacements.size() != face.replacements.size() || slot->typeGrants.size() != face.statics.size()) {
        auto fresh = std::make_shared<ParsedSpecs>();
        fresh->triggers.reserve(face.triggers.size());
        for (const ScriptAbility &t : face.triggers) {
            fresh->triggers.append(TriggerSpec::parse(t));
        }
        fresh->replacements.reserve(face.replacements.size());
        for (const ScriptAbility &r : face.replacements) {
            fresh->replacements.append(ReplacementSpec::parse(face, r));
        }
        const qsizetype staticCount = face.statics.size();
        if (staticCount > 0) {
            fresh->typeGrants.reserve(staticCount);
            fresh->ptStatics.reserve(staticCount);
            fresh->colorStatics.reserve(staticCount);
            fresh->keywordGrantsPlain.reserve(staticCount);
            fresh->keywordGrantsBattlefield.reserve(staticCount);
            fresh->loseAbilities.reserve(staticCount);
            for (const ScriptAbility &s : face.statics) {
                fresh->typeGrants.append(TypeGrant::parse(s, face.svars));
                fresh->ptStatics.append(PtStatic::parse(s, face.svars));
                fresh->colorStatics.append(ColorStatic::parse(s, face.svars));
                fresh->keywordGrantsPlain.append(KeywordGrant::parse(s, face.svars, false));
                fresh->keywordGrantsBattlefield.append(KeywordGrant::parse(s, face.svars, true));
                fresh->loseAbilities.append(LoseAbilitiesStatic::parse(s, face.svars));
            }
        }
        slot = fresh;
    }
    return *slot;
}

TriggerSpec cachedTriggerSpec(const CardFace &face, const ScriptAbility &line)
{
    const int index = indexIn(face.triggers, line);
    return index >= 0 ? parsedSpecs(face).triggers.at(index) : TriggerSpec::parse(line);
}

ReplacementSpec cachedReplacementSpec(const CardFace &face, const ScriptAbility &line)
{
    const int index = indexIn(face.replacements, line);
    return index >= 0 ? parsedSpecs(face).replacements.at(index) : ReplacementSpec::parse(face, line);
}

TypeGrant cachedTypeGrant(const CardFace &face, const ScriptAbility &line)
{
    const int index = indexInOrEqual(face.statics, line);
    return index >= 0 ? parsedSpecs(face).typeGrants.at(index) : TypeGrant::parse(line, face.svars);
}

PtStatic cachedPtStatic(const CardFace &face, const ScriptAbility &line)
{
    const int index = indexInOrEqual(face.statics, line);
    return index >= 0 ? parsedSpecs(face).ptStatics.at(index) : PtStatic::parse(line, face.svars);
}

ColorStatic cachedColorStatic(const CardFace &face, const ScriptAbility &line)
{
    const int index = indexInOrEqual(face.statics, line);
    return index >= 0 ? parsedSpecs(face).colorStatics.at(index) : ColorStatic::parse(line, face.svars);
}

KeywordGrant cachedKeywordGrant(const CardFace &face, const ScriptAbility &line, bool battlefieldStatic)
{
    const int index = indexInOrEqual(face.statics, line);
    if (index < 0) {
        return KeywordGrant::parse(line, face.svars, battlefieldStatic);
    }
    const ParsedSpecs &specs = parsedSpecs(face);
    return battlefieldStatic ? specs.keywordGrantsBattlefield.at(index) : specs.keywordGrantsPlain.at(index);
}

LoseAbilitiesStatic cachedLoseAbilitiesStatic(const CardFace &face, const ScriptAbility &line)
{
    const int index = indexInOrEqual(face.statics, line);
    return index >= 0 ? parsedSpecs(face).loseAbilities.at(index) : LoseAbilitiesStatic::parse(line, face.svars);
}

} // namespace rules
