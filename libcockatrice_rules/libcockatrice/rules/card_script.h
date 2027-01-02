// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_CARD_SCRIPT_H
#define COCKATRICE_RULES_CARD_SCRIPT_H

#include "rules_primitives.h"

#include <QList>
#include <QMap>
#include <QPair>
#include <QString>
#include <QStringList>
#include <memory>

/**
 * Parsed form of a Forge card script (forge-gui/res/cardsfolder). The scripts are read at
 * runtime from a folder the operator configures; none are shipped with Cockatrice.
 *
 * A script is a list of `Key:Value` lines, one face per block, faces separated by a line
 * reading `ALTERNATE`. Ability-like values (`A:`, `T:`, `S:`, `R:` lines and ability SVars)
 * are ` | `-separated `Key$ Value` pairs.
 */
class QReadWriteLock;

namespace rules
{

struct ParsedSpecs;
struct CachedFaceSupport;
struct CachedMemoryUse;

/// Guards every SpecCache slot: the three lookups that fill them and the copy of a face, which reads them.
QReadWriteLock &specCacheLock();

/// Lazily built parse of a face's `T:` and `R:` lines (see parsed_specs.h), checkSupport() verdict and memoryUseOf()
/// answer. Each entry keeps a copy of the face it was made from and is used only while sameFaceContent() says the face
/// still matches it, so a face edited in place is read afresh. That check is also why a copy of a face can share the
/// entries: a temporary copy is served without working the answer out again, and a copy that is then edited rebuilds
/// its own. The face an entry keeps has empty slots (clear()), so entries never hold on to older entries.
struct SpecCache
{
    SpecCache() = default;
    SpecCache(const SpecCache &other) noexcept;
    SpecCache &operator=(const SpecCache &other) noexcept;
    void clear() noexcept
    {
        parsed.reset();
        support.reset();
        memory.reset();
    }
    std::shared_ptr<const ParsedSpecs> parsed;
    std::shared_ptr<const CachedFaceSupport> support;
    std::shared_ptr<const CachedMemoryUse> memory;
};

/// One `Key$ Value | Key$ Value` line, kept in source order.
struct ScriptAbility
{
    /// The first pair's key: `SP`, `AB`, `DB` (spell, activated, sub-ability), `Mode` (trigger,
    /// static) or `Event` (replacement).
    QString kind;
    /// The first pair's value: the API type for SP/AB/DB, the mode or event otherwise.
    QString api;
    /// Every pair after the first, in order. A key may repeat in malformed scripts; the
    /// first occurrence wins in param().
    QList<QPair<QString, QString>> params;

    [[nodiscard]] bool has(const QString &key) const;
    [[nodiscard]] QString param(const QString &key, const QString &fallback = {}) const;

    /// A True/False parameter: true only when the trimmed value is `True` (exact case unless `cs` says otherwise).
    [[nodiscard]] bool flag(const QString &key, Qt::CaseSensitivity cs = Qt::CaseSensitive) const;

    /// For support checks: Absent (no key), True, or Other (present and not `True`, which the check refuses).
    enum class FlagState
    {
        Absent,
        True,
        Other
    };
    [[nodiscard]] FlagState flagState(const QString &key, Qt::CaseSensitivity cs = Qt::CaseSensitive) const;

    /// Parses `SP$ Draw | NumCards$ 2`. Returns an ability with an empty kind when the text is
    /// not in that form (a plain SVar such as `Count$Valid Creature.YouCtrl` is not).
    static ScriptAbility parse(const QString &text);

    /// `ChangeZone | Origin$ Stack | Destination$ Exile` with no subject: "exile CARDNAME" as the last step of a spell.
    /// The server sends the resolving spell to exile instead of the graveyard (TGT-NONE); there is no move to plan.
    [[nodiscard]] bool isSpellSelfExile() const;
    [[nodiscard]] bool isValid() const
    {
        return !kind.isEmpty();
    }

    /// Same kind, API and parameters, in the same order.
    friend bool operator==(const ScriptAbility &a, const ScriptAbility &b)
    {
        // Every member is named here, so adding one stops the build: compare it too, and give it an edit in
        // SameFaceContentTest.EveryFieldCounts.
        const auto &[kind, api, params] = a;
        const auto &[kind2, api2, params2] = b;
        return kind == kind2 && api == api2 && params == params2;
    }
    friend bool operator!=(const ScriptAbility &a, const ScriptAbility &b)
    {
        return !(a == b);
    }
};

/// KW-OVERLOAD (CR 702.96): the SVar CardScript::parse stores the overloaded form of the spell in.
inline const QString kOverloadSpellSVar = keywordSVar(u"OverloadSpell");

/// KW-OVERLOAD: @p spell (the face's one `SP$` line) with "target" changed to "each": `Destroy` becomes `DestroyAll`,
/// `ChangeZone` from the battlefield `ChangeZoneAll` and so on, `ValidTgts$` becoming the cards it acts on. Returns an
/// invalid ability and sets @p reason when the line has no such form (a player target, an API with no `All` form, or
/// a sub-ability that reads the target).
ScriptAbility overloadedSpell(const ScriptAbility &spell, const QMap<QString, QString> &svars, QString &reason);

/// Parses a `PT:` value such as `2/3` or `-1/3`. False when it is not two plain integers (`*/2`, empty,
/// a single number).
bool parsePT(const QString &pt, int &power, int &toughness);

/// Splits a `PT:` value at its slash into the two sides as written (`*`, `1+*`, `3`). False without
/// exactly one slash.
bool splitPT(const QString &pt, QString &power, QString &toughness);

/// A side of `PT:` that is a plain integer (`3`, `-1`). False for `*`, `1+*` and empty.
bool parsePTSide(const QString &side, int &value);

struct CardFace
{
    QString name;
    QString manaCost;
    QString types;
    QString pt;
    QString loyalty;
    QString colors;
    QString oracle;
    /// `CopyFaceFrom:` names another card whose face this one reuses (some split cards). The
    /// face then has no Name: or abilities of its own.
    QString copyFaceFrom;
    QStringList keywords;              ///< `K:` lines, verbatim.
    QList<ScriptAbility> abilities;    ///< `A:` lines.
    QList<ScriptAbility> triggers;     ///< `T:` lines.
    QList<ScriptAbility> statics;      ///< `S:` lines.
    QList<ScriptAbility> replacements; ///< `R:` lines.
    /// `SVar:Name:Value`, value verbatim. Use ScriptAbility::parse on values that are abilities.
    QMap<QString, QString> svars;
    /// Line keys the parser does not know, in order, for the coverage report.
    QStringList unknownKeys;
    /// PREPARED-1 (CR 723.2a): this face is the prepare spell (the inset frame) of a card with `AlternateMode:Prepare`.
    bool prepareSpell = false;
    /// `SPECIALIZE:<COLOR>` (Alchemy): the colour (`WHITE`, `BLUE`, ...) this face is the specialized version for.
    /// Empty on every other face.
    QString specializeColor;
    /// Parsed `T:` and `R:` lines, filled by parsedSpecs().
    mutable SpecCache specCache;

    /// Base power and toughness from `PT:`, or false when absent or not plain integers (`*/*`).
    bool basePowerToughness(int &power, int &toughness) const;
};

/// Whether @p a and @p b have the same contents: every field but specCache. The per-face caches keep a copy of the
/// face they were made from and compare it with this. The copy shares its strings and lists with the face (Qt's
/// implicit sharing), so while neither is edited each field compares by address; an edit detaches the face's field
/// and it then compares by value.
bool sameFaceContent(const CardFace &a, const CardFace &b);

/// A copy of @p face's content fields with an empty specCache, avoiding SpecCache::operator='s global write lock
/// when a cache entry stores its snapshot face (#4650).
CardFace copyFaceContent(const CardFace &face);

/// Cleave (CR 702.148): the index in `face.abilities` of the `SP$` line a cast runs: the normal spell line, or the
/// cleave line (a second `SP$` line marked `NonBasicSpell$ True`) when @p cleave is true. Returns -1 when the face has
/// no such line; @p multiple says the face has several `SP$` lines in a shape this can't pair (normal and cleave).
int spellAbilityIndexForCast(const CardFace &face, bool cleave, bool *multiple = nullptr);

/// Whether the spell @p face is cast as can have one target at most, so the first target chosen is its only one. False
/// when it could take more (TargetMax$, a second targeted step, modes) or the script does not settle it.
bool spellTakesOneTarget(const CardFace &face);

/// The same for activated ability @p abilityIndex of @p face (an `A:` line and its SubAbility chain): whether it can
/// have one target at most, so the first target chosen is its only one.
bool abilityTakesOneTarget(const CardFace &face, int abilityIndex);

/// KW-FIREBENDING: the amount of a `K:Firebending` line: `Firebending:<N>` (a plain positive integer), `Firebending:X`
/// or `Firebending:X:, where X is ...` (the text is for the reader only). X counts only when @p svars define it as a
/// count the server reads. Returns `N` or `X`, or an empty string when the amount can't be read.
/// The ability line a graveyard token-copy keyword stands for (CR 702.128a Embalm): "<cost>, exile this card from your
/// graveyard: create a token that's a copy of it, except it's <colour>, a <type> in addition, and has no mana cost.
/// Activate only as a sorcery." @p family is `Embalm` or `Eternalize` (CR 702.129a: black 4/4); empty when @p family is
/// not one, or @p cost is empty or has
/// `| $ : <` (left manual).
QString graveyardTokenCopyAbility(const QString &family, const QString &cost);

/// The ability line for a graveyard keyword, printed or granted (one text source): `Embalm` (graveyardTokenCopyAbility)
/// or `Encore` (CR 702.141). For Encore the SVar its RepeatSubAbility$ names is written into @p svars when given.
/// Empty when @p family is another keyword or @p cost is empty or has `| $ : <`.
QString graveyardKeywordAbility(const QString &family, const QString &cost, QMap<QString, QString> *svars = nullptr);

QString firebendingAmount(const QString &line, const QMap<QString, QString> &svars);

/// STICKERSHEET: one sticker printed on a sticker sheet (`K:StickerSheet:STK1,STK2,...`, each name an SVar such as
/// `Kind$ Ability | Tickets$ 2 | Text$ Flying | Keywords$ Flying`).
struct StickerSpec
{
    QString svar;    ///< the SVar the sheet names it by
    QString kind;    ///< `Name`, `Art`, `Ability` or `PT`
    QString word;    ///< Name stickers: the word
    int tickets = 0; ///< the ticket cost; 0 for name and art stickers (free)
    int power = 0;   ///< PT stickers
    int toughness = 0;
    QString text;     ///< Ability stickers: the rules text
    QString keywords; ///< Ability stickers: `Keywords$` verbatim
    /// What a card records once the sticker is on it: `Name:<word>`, `Art`, `Ability:<text>` or `PT:<p>/<t>`.
    QString label() const;
};

/// The stickers a `K:StickerSheet:` line lists, in order, read from @p svars. Empty when @p line is not a sheet line
/// or any listed sticker is missing or not one of the four kinds (the sheet is then not read at all).
QList<StickerSpec> parseStickerSheet(const QString &line, const QMap<QString, QString> &svars);

struct CardScript
{
    QList<CardFace> faces;
    /// `AlternateMode:` value (`Split`, `DoubleFaced`, `Adventure`, `Modal`, `Flip`, ...), or empty.
    QString alternateMode;

    [[nodiscard]] bool isSplit() const
    {
        return alternateMode == QLatin1String("Split") && faces.size() == 2;
    }
    /// Name Cockatrice uses for the whole card: "Fire // Ice" for split cards, else the front face.
    [[nodiscard]] QString cockatriceName() const;
    [[nodiscard]] int faceIndex(const QString &name) const;

    static CardScript parse(const QString &text);
};

} // namespace rules

#endif
