// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "memory_spec.h"

#include "defined_spec.h"
#include "effect_registry.h"
#include "player_spec.h"
#include "scoped_value.h"
#include "script_support.h"

#include <QHash>
#include <QMutex>
#include <QMutexLocker>
#include <QSet>

namespace rules
{

namespace
{

/// The links of one ability in source order: @p ability, then every SVar of @p face its parameters name that is itself
/// an ability, depth first.
void walk(const CardFace &face, const ScriptAbility &ability, QSet<QString> &seen, QList<ScriptAbility> &links)
{
    links.append(ability);
    for (const auto &param : ability.params) {
        for (const QString &part : param.second.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
            const QString name = part.trimmed();
            if (seen.contains(name) || !face.svars.contains(name)) {
                continue;
            }
            seen.insert(name);
            const ScriptAbility next = ScriptAbility::parse(face.svars.value(name));
            if (next.isValid()) {
                walk(face, next, seen, links);
            }
        }
    }
}

bool linkRemembers(const ScriptAbility &link)
{
    for (const auto &param : link.params) {
        if (param.first.startsWith(QLatin1String("Remember")) && param.second.trimmed() != QLatin1String("False")) {
            return true;
        }
    }
    return false;
}

bool textReads(const QStringList &values)
{
    for (const QString &value : values) {
        if (value.contains(QLatin1String("Remembered"))) {
            return true;
        }
    }
    return false;
}

/// Whether @p link makes a new object (an Effect or a delayed trigger) that carries what its chain remembered: a
/// read after it reads the carried set, not this chain's own.
bool startsAnObject(const ScriptAbility &link)
{
    return link.api == QLatin1String("Effect") || link.api == QLatin1String("DelayedTrigger");
}

struct Root
{
    QString source; ///< `A:0`, `T:1`, `K:0`, `R:0`, `Chapter:<SVar>`, or empty for statics.
    bool remembers = false;
    bool readsFirst = false;   ///< reads Remembered before any link of its chain remembers.
    bool readsCarried = false; ///< reads Remembered after an Effect / DelayedTrigger link made a new object.
};

Root classify(const CardFace &face, const ScriptAbility &line, const QString &source)
{
    Root root;
    root.source = source;
    QSet<QString> seen;
    QList<ScriptAbility> links;
    walk(face, line, seen, links);
    bool rememberedSoFar = false;
    bool newObject = false;
    for (const ScriptAbility &link : links) {
        // The link's values, and the text of the plain SVars (a count, an amount) they name.
        QStringList own;
        for (const auto &param : link.params) {
            own.append(param.second);
            for (const QString &part : param.second.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
                const QString name = part.trimmed();
                if (face.svars.contains(name) && !ScriptAbility::parse(face.svars.value(name)).isValid()) {
                    own.append(face.svars.value(name));
                }
            }
        }
        if (!rememberedSoFar && textReads(own)) {
            root.readsFirst = true;
            root.readsCarried = root.readsCarried || newObject;
        }
        if (linkRemembers(link)) {
            rememberedSoFar = true;
            root.remembers = true;
        } else if (startsAnObject(link)) {
            // T7-025: the Effect / delayed trigger is a different object; the set it reads was carried into it.
            rememberedSoFar = false;
            newObject = true;
        }
    }
    return root;
}

thread_local bool probing = false;

MemoryUse compute(const CardFace &face)
{
    QList<Root> roots;
    for (int i = 0; i < face.abilities.size(); ++i) {
        roots.append(classify(face, face.abilities[i], QStringLiteral("A:%1").arg(i)));
    }
    for (int i = 0; i < face.triggers.size(); ++i) {
        roots.append(classify(face, face.triggers[i], QStringLiteral("T:%1").arg(i)));
    }
    for (const ScriptAbility &line : face.statics) {
        roots.append(classify(face, line, {}));
    }
    for (int i = 0; i < face.replacements.size(); ++i) {
        roots.append(classify(face, face.replacements[i], QStringLiteral("R:%1").arg(i)));
    }
    for (int k = 0; k < face.keywords.size(); ++k) {
        const QString &keyword = face.keywords[k];
        // `K:Chapter:3:DBOne,DBTwo,DBThree`: each SVar is the first link of one chapter.
        const QStringList parts = keyword.split(QLatin1Char(':'));
        // ETB-REPLACEMENT-MEMORY: `K:ETBReplacement:<Type>:<SVar>` runs its SVar as the permanent enters, and what it
        // remembers stays on the permanent for later abilities (the server keeps that memory), so it is a producer
        // root like a chapter. Only when the keyword line is one the support check reads and its SVar chain is
        // supported (judged with the other writers below, by the `K:<i>` source).
        if (parts.size() >= 3 && parts[0] == QLatin1String("ETBReplacement")) {
            const ScriptAbility entering = ScriptAbility::parse(face.svars.value(parts[2].trimmed()));
            if (entering.isValid()) {
                roots.append(classify(face, entering, QStringLiteral("K:%1").arg(k)));
            }
            continue;
        }
        if (parts.size() < 3 || parts[0] != QLatin1String("Chapter")) {
            continue;
        }
        for (const QString &name : parts[2].split(QLatin1Char(','), Qt::SkipEmptyParts)) {
            const ScriptAbility chapter = ScriptAbility::parse(face.svars.value(name.trimmed()));
            if (chapter.isValid()) {
                roots.append(classify(face, chapter, QStringLiteral("Chapter:") + name.trimmed()));
            }
        }
    }

    MemoryUse use;
    for (int writer = 0; writer < roots.size(); ++writer) {
        if (!roots[writer].remembers) {
            continue;
        }
        for (int reader = 0; reader < roots.size(); ++reader) {
            // A different ability reads what this one remembered, or this very chain reads it after an Effect /
            // DelayedTrigger link carried it into a new object (T7-025).
            if (reader == writer ? roots[reader].readsCarried : roots[reader].readsFirst) {
                use.persistsRemembered = true;
            }
        }
    }
    if (use.persistsRemembered) {
        const FaceSupport support = [&face] {
            const ScopedValue<bool> probe(probing, true);
            return checkSupport(face);
        }();
        for (const Root &root : roots) {
            if (!root.remembers || root.source.isEmpty()) {
                continue;
            }
            if (root.source.startsWith(QLatin1String("R:"))) {
                // A replacement body never stores what it remembers on the permanent, automated or not.
                use.writerUnsupported = true;
                continue;
            }
            if (root.source.startsWith(QLatin1String("Chapter:"))) {
                // Judged with a remembered set in hand: a chapter that also reads the memory is not manual for that.
                // The probe keeps the check from asking for this very answer.
                const ScriptAbility chapter =
                    ScriptAbility::parse(face.svars.value(root.source.section(QLatin1Char(':'), 1)));
                const bool manual = [&face, &chapter] {
                    const ScopedValue<bool> probe(probing, true);
                    return !checkAbilityChain(face, chapter, true).isEmpty();
                }();
                use.writerUnsupported = use.writerUnsupported || manual;
                continue;
            }
            if (root.source.startsWith(QLatin1String("K:"))) {
                use.writesAsItEnters = true;
                // An ETB-replacement producer: its keyword line must be a shape the support check reads, and the
                // SVar it runs a chain the resolver supports.
                const QStringList kparts = face.keywords[root.source.mid(2).toInt()].split(QLatin1Char(':'));
                bool keywordOk = false;
                for (const KeywordSupport &line : support.keywordLines) {
                    if (line.source == root.source) {
                        keywordOk = line.recognised && line.reasons.isEmpty();
                    }
                }
                const ScriptAbility entering = ScriptAbility::parse(face.svars.value(kparts.value(2).trimmed()));
                const bool manual = [&face, &kparts, &entering] {
                    const ScopedValue<bool> probe(probing, true);
                    return kparts.size() != 3 || !checkAbilityChain(face, entering).isEmpty();
                }();
                if (!keywordOk || manual) {
                    use.writerUnsupported = true;
                }
                continue;
            }
            for (const AbilitySupport &ability : support.abilities) {
                // A writer that also reads its own memory raises `condition:Remembered-without-producer` only because
                // this very answer is not known yet (the probe above answers "no stored memory"). That reason alone
                // does not make the writer one a player has to resolve by hand.
                const bool onlyOwnRead =
                    ability.reasons.size() == 1 &&
                    ability.reasons.first() == QLatin1String("condition:Remembered-without-producer");
                if (ability.source == root.source && !ability.supported && !onlyOwnRead) {
                    use.writerUnsupported = true;
                }
            }
        }
    }
    return use;
}

/// Everything about the face that decides the answer, so equal faces share one entry.
QString keyOf(const CardFace &face)
{
    QStringList parts{face.name, face.keywords.join(QLatin1Char('\n'))};
    for (const QList<ScriptAbility> *lines : {&face.abilities, &face.triggers, &face.statics, &face.replacements}) {
        for (const ScriptAbility &line : *lines) {
            parts.append(line.kind + QLatin1Char('$') + line.api);
            for (const auto &param : line.params) {
                parts.append(param.first + QLatin1Char('$') + param.second);
            }
            parts.append(QStringLiteral("|"));
        }
        parts.append(QStringLiteral("||"));
    }
    for (auto it = face.svars.cbegin(); it != face.svars.cend(); ++it) {
        parts.append(it.key() + QLatin1Char(':') + it.value());
    }
    return parts.join(QLatin1Char('\x1f'));
}

/// The process-wide memoryUseOf answers, keyed by face contents. Emptied when EffectRegistry::generation() moves (a
/// check registered or removed can change whether a writer is automated) and when it reaches kMemoryUseCacheLimit, so
/// faces made on the fly (probe faces, test faces) cannot grow it over the server's uptime.
struct MemoryUseCache
{
    QMutex mutex;
    QHash<QString, MemoryUse> entries;
    quint64 generation = 0;
};

MemoryUseCache &memoryUseCache()
{
    static MemoryUseCache cache;
    return cache;
}

} // namespace

bool memoryProbeActive()
{
    return probing;
}

QList<RememberObjectPart> rememberObjectParts(const QString &value)
{
    QList<RememberObjectPart> parts;
    for (const QString &raw : value.split(QLatin1Char('&'), Qt::SkipEmptyParts)) {
        RememberObjectPart part;
        part.form = raw.trimmed();
        if (part.form.isEmpty()) {
            continue;
        }
        if (part.form == QLatin1String("Caster")) {
            // An Effect's `Caster` is the player who cast the spell that made it: the Effect's controller. The word
            // means something else elsewhere (a cast restriction's `Caster$`), so only this reader folds it to `You`.
            part.form = QStringLiteral("You");
        }
        if (DefinedSpec::parse(part.form).isSupported()) {
            part.supported = true; // a card form the shared Defined reader names
        } else if (PlayerSpec::parse(part.form).kind != PlayerSpec::Kind::Unsupported) {
            part.player = true;
            part.supported = true; // a player form
        }
        parts.append(part);
    }
    return parts;
}

bool readsStoredMemory(const CardFace &face)
{
    const MemoryUse use = memoryUseOf(face);
    return use.persistsRemembered && !use.writerUnsupported;
}

MemoryUse memoryUseOf(const CardFace &face)
{
    if (probing) {
        return {};
    }
    MemoryUseCache &cache = memoryUseCache();
    // Read before computing, so a registration made meanwhile leaves this answer out of the cache rather than in it.
    const quint64 generation = EffectRegistry::instance().generation();
    const QString key = keyOf(face);
    {
        QMutexLocker lock(&cache.mutex);
        if (cache.generation == generation) {
            if (const auto it = cache.entries.constFind(key); it != cache.entries.constEnd()) {
                return *it;
            }
        }
    }
    const MemoryUse use = compute(face);
    QMutexLocker lock(&cache.mutex);
    if (generation != EffectRegistry::instance().generation()) {
        return use; // worked out against checks that have changed since: answer it, don't keep it
    }
    if (cache.generation != generation || cache.entries.size() >= kMemoryUseCacheLimit) {
        cache.entries.clear();
        cache.generation = generation;
    }
    cache.entries.insert(key, use);
    return use;
}

qsizetype memoryUseCacheSize()
{
    MemoryUseCache &cache = memoryUseCache();
    QMutexLocker lock(&cache.mutex);
    return cache.entries.size();
}

bool chainRemembers(const CardFace &face, const ScriptAbility &root)
{
    return classify(face, root, {}).remembers;
}

} // namespace rules
