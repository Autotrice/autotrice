// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_SET_STATE_SPEC_H
#define COCKATRICE_RULES_SET_STATE_SPEC_H

#include "card_script.h"
#include "cost.h"
#include "valid_selector.h"

#include <QList>
#include <QString>
#include <QStringList>

namespace rules
{

/**
 * What a card says about changing a card's face or state (XFORM-S1a). Parsing only: nothing here
 * transforms, flips or melds a card. It reads the `SetState` ability API (`A:AB$ / SP$ SetState`,
 * and `DB$ SetState` SVars), the `Meld` API, and the `Daybound` / `Nightbound` keywords. Faces come
 * from the existing CardScript model (`ALTERNATE` splits faces, `AlternateMode:` names the kind).
 * Triggers that react to a transform (`Mode$ Transformed`) are not part of this spec.
 */
struct SetStateSpec
{
    enum Mode
    {
        UnknownMode,
        Transform,    ///< `Mode$ Transform`: swap to the other face of a double-faced card
        Flip,         ///< `Mode$ Flip`: flip card (Kamigawa), not a transform
        TurnFaceUp,   ///< `Mode$ TurnFaceUp`
        TurnFaceDown, ///< `Mode$ TurnFaceDown`
        Specialize,   ///< `Mode$ Specialize`: the Specialize keyword (Alchemy)
        Unspecialize, ///< `Mode$ Unspecialize` (Alchemy)
        Meld,         ///< `AB$/DB$ Meld`: the Name/Primary/Secondary fields are filled
    };

    enum Target
    {
        Self,     ///< the source card (`Defined$ Self`, or no Defined$ and no ValidTgts$)
        Targeted, ///< `ValidTgts$` or `Defined$ Targeted`
        Other,    ///< another `Defined$` (`Remembered`, `TriggeredCard`, ...); never supported
    };

    /// `ConditionPresent$` / `ConditionCompare$` and friends on the ability.
    struct Condition
    {
        QString present;       ///< `ConditionPresent$`
        ValidSelector presentSelector;
        QString compare;       ///< `ConditionCompare$`, empty = `GE1`
        QString zone;          ///< `ConditionZone$`, empty = Battlefield
        QString defined;       ///< `ConditionDefined$`
        QString checkSVar;     ///< `ConditionCheckSVar$`
        QString svarCompare;   ///< `ConditionSVarCompare$`

        [[nodiscard]] bool isEmpty() const
        {
            return present.isEmpty() && defined.isEmpty() && checkSVar.isEmpty() && zone.isEmpty();
        }
        /// Reasons this condition cannot be checked (empty = checkable).
        [[nodiscard]] QStringList unsupportedReasons() const;
    };

    QString kind;               ///< `AB`, `SP` or `DB`
    Mode mode = UnknownMode;
    QString modeText;           ///< `Mode$` as written (empty for Meld)
    Target target = Self;
    QString defined;            ///< `Defined$` as written
    QString validTgts;          ///< `ValidTgts$`
    ValidSelector tgts;
    QString choices; ///< `Choices$`: pick the permanent from this selector instead of targeting
    ValidSelector choicesSelector;
    /// `FaceDownSetType$` (TurnFaceDown only): the extra types the face-down permanent has; always includes `Creature`.
    /// `FaceDownPower$`/`FaceDownToughness$` are judged with it and only Forge's default 2/2 is resolved.
    QStringList faceDownSetType;
    Cost cost;                  ///< AB only (via Cost::parse); empty otherwise
    QString costText;
    bool sorcerySpeed = false;  ///< `SorcerySpeed$ True`
    int activationLimit = 0;    ///< `ActivationLimit$`
    bool optional = false;      ///< `Optional$ True`
    bool rememberChanged = false; ///< `RememberChanged$ True`
    /// `RevealFirst$ True` (TurnFaceUp only): the card is shown to every player before it is turned up.
    bool revealFirst = false;
    /// `ValidNewFace$ <selector>` (TurnFaceUp only): the card is turned up only if the face it would show matches.
    QString validNewFace;
    ValidSelector newFaceSelector;
    QString subAbility;         ///< `SubAbility$` name; the chain is the caller's business
    Condition condition;

    // Meld only.
    QString meldName;      ///< `Name$`: the melded card
    QString meldPrimary;   ///< `Primary$`
    QString meldSecondary; ///< `Secondary$`

    /// Why this ability is not supported, as short `category:detail` strings. Empty = supported.
    QStringList reasons;

    [[nodiscard]] bool isSupported() const
    {
        return reasons.isEmpty();
    }

    /// Parses one ability line whose API is `SetState` or `Meld`. False for other APIs. `face` supplies the SVars an
    /// `AB$` line's `CheckSVar$` names; when it is null they are not judged.
    static bool parseAbility(const CardFace *face, const ScriptAbility &line, SetStateSpec &out);

    static QString modeName(Mode mode);
};

/// `K:Daybound` and `K:Nightbound` on a face.
struct DayNightKeywords
{
    bool daybound = false;
    bool nightbound = false;
    [[nodiscard]] bool any() const
    {
        return daybound || nightbound;
    }
    static DayNightKeywords parse(const CardFace &face);
};

/// What the face model exposes about a card's faces, as far as transforming goes.
struct FaceLayout
{
    QString alternateMode;  ///< `AlternateMode:` value
    QStringList faceNames;  ///< `Name:` of each face, in order
    bool doubleFaced = false; ///< `DoubleFaced` with two faces: Transform is meaningful
    bool flip = false;        ///< `Flip` with two faces
    bool meld = false;        ///< `AlternateMode:Meld`
    bool daybound = false;    ///< any face has `Daybound`
    bool nightbound = false;  ///< any face has `Nightbound`

    static FaceLayout of(const CardScript &script);
};

/// Everything a card script says about changing state, per face.
struct CardStateChanges
{
    FaceLayout layout;
    /// Abilities across all faces, in face order: `A:` lines, then SVars (sorted by name).
    QList<SetStateSpec> abilities;
    /// Index into the card's faces for each entry of abilities.
    QList<int> faceIndex;
    /// `Daybound`/`Nightbound` on each face (same length as the face list).
    QList<DayNightKeywords> dayNight;

    [[nodiscard]] bool isEmpty() const
    {
        return abilities.isEmpty() && !layout.daybound && !layout.nightbound;
    }
    /// Every ability parsed supported, and day/night faces are consistent (see reasons()).
    [[nodiscard]] bool isSupported() const
    {
        return reasons().isEmpty();
    }
    [[nodiscard]] QStringList reasons() const;

    static CardStateChanges parse(const CardScript &script);
};

} // namespace rules

#endif
