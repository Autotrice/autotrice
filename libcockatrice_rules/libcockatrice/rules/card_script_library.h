// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_CARD_SCRIPT_LIBRARY_H
#define COCKATRICE_RULES_CARD_SCRIPT_LIBRARY_H

#include "card_script.h"

#include <QHash>
#include <QList>
#include <QMutex>
#include <QSet>
#include <QString>
#include <QStringList>
#include <functional>
#include <memory>

namespace rules
{

/**
 * Parses a client-supplied type line or space-separated list of types (e.g. "Token Artifact — Heartwood"
 * or "Enchantment Creature — Soldier") into Title-Cased MTG type words matching Forge `Types:` formatting,
 * stripping dashes and any "Token" word while preserving order and deduplicating case-insensitively.
 */
[[nodiscard]] QStringList parseTypeLine(const QString &raw);

/**
 * Index of a Forge cardsfolder. index() reads every script once to map card and face names to
 * files; find() parses a script the first time it is asked for and caches it. Safe to call
 * from several game threads.
 */
class CardScriptLibrary
{
public:
    struct Lookup
    {
        std::shared_ptr<const CardScript> script;
        /// The face the name matched, or -1 for the joined name of a split card ("Fire // Ice").
        int face = -1;
        explicit operator bool() const
        {
            return script != nullptr;
        }
    };

    struct ManualTokenMatch
    {
        QString scriptKey;       ///< Non-empty only when matched unambiguously to a single token script.
        QStringList agreedTypes; ///< Non-empty when multiple scripts agree on Types: (or single script's types).
        explicit operator bool() const
        {
            return !scriptKey.isEmpty() || !agreedTypes.isEmpty();
        }
    };

    /// Indexes every `*.txt` under @a folder. Returns the number of scripts indexed.
    int index(const QString &folder);
    /// Adds one script from text, for tests. @a path only needs to be unique.
    void addScript(const QString &path, const QString &text);

    /// Indexes every `*.txt` under @a folder of Forge token scripts, keyed by lower-case file base name
    /// (`w_1_1_soldier`), because many scripts share a `Name:`. Returns the number indexed.
    int indexTokens(const QString &folder);
    /// Adds one token script from text, for tests.
    void addTokenScript(const QString &key, const QString &text);
    /// The parsed token script for a `TokenScript$` name, or null. Its face is faces[0].
    [[nodiscard]] std::shared_ptr<const CardScript> findToken(const QString &key) const;
    /// The keys of the indexed token scripts whose type line includes @p type ("Dungeon"), unsorted.
    [[nodiscard]] QStringList tokenKeysWithType(const QString &type) const;
    [[nodiscard]] int tokenCount() const;
    /// Resolves a manually created token against indexed token scripts using normalized name, color, P/T, and optional
    /// explicit types. Returns a unique script key when unambiguous, agreed types when scripts agree on types, or
    /// empty.
    [[nodiscard]] ManualTokenMatch matchManualToken(const QString &name,
                                                    const QString &color,
                                                    const QString &pt,
                                                    const QStringList &explicitTypes = {}) const;

    /// Reads the alternate card names out of every `*.txt` under @a folder of Forge edition files: a line such as
    /// `343 M Olivia, Crimson Bride @Artist ${"flavorName": "Sisters of the Undead"}` says that printing's title is
    /// another name of the card. Call it after index(): a line whose card isn't indexed is skipped. Returns how
    /// many files were read.
    int indexEditions(const QString &folder);
    /// Reads the alternate names of one edition file's text, for tests.
    void addEdition(const QString &text);
    /// The card's own name when @p name is only an alternate name of it, else @p name unchanged.
    [[nodiscard]] QString realName(const QString &name) const;

    /// The script for a card name: exact (any case) first, then with accents, typographic quotes and the spacing
    /// around " // " folded away, then as an alternate name (a printing's flavor name). A split card's joined name has
    /// face -1; the joined "Front // Back" name of an adventure, omen, prepare, modal or double-faced card is its front
    /// face. Joined alternate names work the same way.
    [[nodiscard]] Lookup find(const QString &cardName) const;
    /// The key find() falls back to: lower case, no accents, plain quotes, " // " spaced. For tests.
    [[nodiscard]] static QString foldName(const QString &name);
    [[nodiscard]] int size() const;
    /// Every creature subtype on a `Types:` line of a Creature, Kindred or Tribal face indexed so far, sorted. Empty
    /// when no such script was indexed (no cardsfolder).
    [[nodiscard]] QStringList creatureTypes() const;
    /// Every land subtype on a `Types:` line of a Land face indexed so far (Forest, Gate, Desert, ...), sorted, and
    /// only the words that never appear as a subtype off a land line (Dryad Arbor's Dryad is not a land type).
    /// Empty when no such script was indexed (no cardsfolder).
    [[nodiscard]] QStringList landTypes() const;
    /// Q3c: the type line and mana cost the index read for one card (its front face; a split card has none).
    struct FaceStub
    {
        QString name;
        QString types;
        QString manaCost;
    };
    /// Q3c: the names, sorted, of the indexed cards whose front face @p keep accepts (a random card name).
    [[nodiscard]] QStringList namesWhere(const std::function<bool(const FaceStub &)> &keep) const;
    /// Every indexed file, for the coverage tool.
    [[nodiscard]] QStringList paths() const;
    [[nodiscard]] std::shared_ptr<const CardScript> load(const QString &path) const;
    /// A token that lives exactly as long as this library. A cache of faces built from this library's scripts keeps a
    /// weak reference to it and drops those faces once it has expired, so they don't outlive the scripts.
    [[nodiscard]] std::weak_ptr<const void> lifetime() const
    {
        return lifetimeToken;
    }

private:
    struct Entry
    {
        QString path;
        QString faceName; ///< Empty for a split card's joined name.
    };
    struct TokenIndexEntry
    {
        QString key;
        QString colorBucket;
        QString pt;
        QStringList types;
    };
    void indexText(const QString &path, const QString &text);
    void indexTokenText(const QString &key, const QString &text);
    /// Makes @p alternate another name of @p entry. Two cards sharing one leave it unknown,
    /// except that a card wins over its rebalanced "A-" version. The mutex must be held.
    void addAlternateName(const QString &alternate, const Entry &entry);
    static const QSet<QString> &twoFacedModes();

    mutable QMutex mutex;
    std::shared_ptr<const int> lifetimeToken = std::make_shared<const int>(0); ///< See lifetime().
    QHash<QString, Entry> byName;                                              ///< Keyed by lower-case name.
    QHash<QString, Entry> byFoldedName;                                        ///< Keyed by foldName().
    /// Alternate names, keyed by foldName(). Read only when no card has the name itself; an entry without a path is a
    /// name two cards share.
    QHash<QString, Entry> byAlternateName;
    QHash<QString, QString> tokenPaths;                        ///< Token scripts, keyed by lower-case file base name.
    QHash<QString, QList<TokenIndexEntry>> tokensByFoldedName; ///< Token index entries keyed by normalized token name.
    QHash<QString, QString> inlineText;                        ///< Scripts added with addScript().
    QStringList allPaths;
    QList<FaceStub> frontFaces; ///< Q3c: one per indexed card, read by namesWhere().
    QSet<QString> creatureTypeSet;
    QSet<QString> landTypeSet;
    QSet<QString> nonLandSubtypeSet; ///< subtypes seen on a type line without Land, to tell a land type from e.g. Dryad
    mutable QHash<QString, std::shared_ptr<const CardScript>> cache;
};

} // namespace rules

#endif
