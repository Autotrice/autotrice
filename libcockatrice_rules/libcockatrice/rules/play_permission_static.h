// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_PLAY_PERMISSION_STATIC_H
#define COCKATRICE_RULES_PLAY_PERMISSION_STATIC_H

#include "card_script.h"
#include "static_condition.h"
#include "valid_selector.h"

#include <QString>
#include <QStringList>

namespace rules
{

/**
 * A static that lets its controller play cards from a zone other than the hand:
 * `S:Mode$ Continuous | Affected$ <selector> | AffectedZone$ Graveyard|Exile|Library | MayPlay$ True`.
 *
 * The permission is read. Price words (`RaiseCost$`, `MayPlayWithoutManaCost$`, `MayPlayAltManaCost$`,
 * `MayPlayIgnoreType$`, `MayPlayIgnoreColor$`) are only recorded here: nothing in this file pays costs. A condition
 * (`CheckSVar$`, `IsPresent$`, `Condition$`) is kept in `condition` for the server to judge. Lines that limit the use
 * by `ValidSA$` or grant a look the server can't show keep a specific reason and stay manual. Lines without `MayPlay$`
 * are not this static (kind None).
 *
 * `MayPlayLimit$ N` ("play N of them each turn") is read into `limit`; the server tracks the per-turn count itself,
 * keyed by the host card and which static line this is (LIVE-LIMIT), whether the selector remembers specific cards
 * (`IsRemembered`, `ExiledWithSource`) or just names every matching card in the zone (Muldrotha, Karador). A value
 * that is not a positive whole number keeps the `mayplay:limit` reason.
 * `AffectedZone$ Exile,Stack` is the Exile permission: the Stack half only keeps Forge's effect on the cast spell.
 * `cmcLEX` (and other `X` numeric tests) are read too; the server binds `X` from SVar X on the host's own face,
 * worked out from the board when the permission is listed (Maralen, Fae Ascendant).
 *
 * `TopLibrary` in the selector is read out of it: it sets `topOnly` and the selector is left with the rest.
 * "You" in the selector means the host's controller; for a card in a graveyard or exile the server judges
 * `YouCtrl` and `YouOwn` by its owner.
 */
struct PlayPermissionStatic
{
    /// `MayPlayPlayer$`: who the permission is for. The default is the host's controller ("you may play").
    enum class Who
    {
        You,          ///< the host's controller
        CardOwner,    ///< the owner of the card played (`MayPlayPlayer$ CardOwner`)
        ActivePlayer, ///< whoever's turn it is (`ActivePlayer`, `Player.Active`)
        AnyPlayer,    ///< every player may play it (`MayPlayPlayer$ Player`)
    };
    bool present = false;
    Who who = Who::You;
    bool withFlash =
        false;    ///< `MayPlayWithFlash$ True`: the spell may be cast at instant speed through this permission
    QString zone; ///< AffectedZone$: Graveyard, Exile or Library; a `Graveyard,Exile` list is read from both zones
    QString
        effectZone; ///< where the host must be for the static to apply: Battlefield (default), Graveyard, Exile, All
    /// Whether AffectedZone$ names @p zoneWord (one Forge zone word, e.g. `Graveyard`); a list names each of its words.
    [[nodiscard]] bool coversZone(const QString &zoneWord) const;
    /// `MayPlayLaterTurn$ True` (engine-written, WARP): the permission is listed only from a turn after the one it was
    /// granted in
    bool laterTurn = false;
    bool topOnly = false;
    ValidSelector affected;
    StaticCondition condition; ///< CheckSVar$ / IsPresent$ / Condition$ on the host; judged by the server on every call
    // Price words, read and recorded; the server prices the cast (castPriceThroughStatic, castSpendConversion).
    bool withoutManaCost = false;
    QString altCost;          ///< MayPlayAltManaCost$ / MayPlayAlternativeCost$ as written
    QString raiseCost;        ///< RaiseCost$ as written
    bool ignoreType = false;  ///< mana is spent as though it were of any type
    bool ignoreColor = false; ///< ... of any color
    int limit = 0;            ///< MayPlayLimit$: how many of the affected cards may be played; 0 means no limit
    /// `MayLookAt$ Player` on this line: everyone may look at the affected cards, so a MayPlay from them needs no
    /// separate reveal.
    bool mayLookPublic = false;
    /// `MayLookAt$ You` on this line: only the host's controller looks. Enough to play from their own hidden zone
    /// (their library top), not from another player's.
    bool mayLookPrivate = false;
    /// `MayPlayDontGrantZonePermissions$ True`: the line only changes a price, it grants no play-from-zone right. It is
    /// read cleanly (no reasons) but lists no permission, so `isSupported()` stays false for the server.
    bool costOnly = false;
    /// FLASHBACK-GRANT: a spell cast with this permission is exiled instead of going to the graveyard
    /// (`ReplaceGraveyard$ Exile`, or a granted Flashback).
    bool exileAfter = false;
    /// FLASHBACK-GRANT: the line gives cards in a graveyard Flashback for their mana cost (`AddKeyword$ Flashback`). A
    /// card without a mana cost can't be cast this way (CR 118.6).
    bool flashback = false;
    /// `ValidSA$ Spell.<mode>`: the permission is only for casting the card through that cast mode (Blitz, Surge,
    /// ...). Empty for the plain `Spell` permission, which is any cast. The server keeps it with the permission so
    /// the spell it cast is priced by that mode and not the normal cost.
    QString castMode;
    QStringList reasons;

    /// True when the server has a permission to list.
    [[nodiscard]] bool isSupported() const
    {
        return present && reasons.isEmpty() && !costOnly;
    }

    static PlayPermissionStatic parse(const ScriptAbility &ability);
};

/// FLASHBACK-GRANT: true for the Pump / PumpAll form that gives cards in a graveyard Flashback until end of turn:
/// `PumpZone$ Graveyard | KW$ Flashback` (for the card's mana cost) or `KW$ Flashback:<plain mana>` (for that cost),
/// and no other pump. A cost with anything but plain mana is not this form.
[[nodiscard]] bool isFlashbackPump(const ScriptAbility &ability);

/// FLASHBACK-GRANT: whether @p manaCost (a face's ManaCost line) is a cost that can be paid: false for `no cost` and
/// for a missing line.
[[nodiscard]] bool hasPayableManaCost(const QString &manaCost);

/**
 * MAYLOOKAT: a static that shows hidden cards while its host is in the right zone:
 * `S:Mode$ Continuous | Affected$ Card.TopLibrary[+YouCtrl|+YouOwn] | AffectedZone$ Library | MayLookAt$ You|Player`,
 * `... | AffectedZone$ Library,Battlefield | Affected$ Card.TopLibrary+YouCtrl,Creature.faceDown+YouDontCtrl`
 * (the top card and face-down permanents), or the exile form `Affected$ Card.IsRemembered / Card.ExiledWithSource |
 * AffectedZone$ Exile | MayLookAt$ You`.
 *
 * For a library, `MayLookAt$ You` lets the host's controller look at the top card of their own library any time (the
 * library's "always look at top card" property). `MayLookAt$ Player` plays with it revealed to everyone ("always
 * reveal top card"). With no owner word the static covers every player's library. A typed selector, a remembered
 * player or a condition the server can't measure keeps a specific reason and stays manual.
 *
 * For exile, a private look (`MayLookAt$ You`) at the selector's cards is read: it is what lets the player see the
 * face of a face-down exiled card (with or without a MayPlay on the line). A shared look at exiled cards
 * (`MayLookAt$ Player`) is not: the server cannot turn a face-down card face up for everyone from a static.
 *
 * For the battlefield, a private look at face-down permanents is read (the card is sent to the looker with its
 * face). A shared hand reveal (`AffectedZone$ Hand | MayLookAt$ Player`, every hand or `Card.OppOwn`) is read: the
 * server reveals those hands to everyone. A private look at a hand is not read.
 *
 * Lines that also carry `MayPlay$` are read here for their look part; PlayPermissionStatic reads the play part.
 */
struct LookTopStatic
{
    enum class Show
    {
        Look,   ///< MayLookAt$ You: the controller looks
        Reveal, ///< MayLookAt$ Player: everyone sees it
    };
    bool present = false;
    Show show = Show::Look;
    bool allLibraries = false; ///< no YouCtrl/YouOwn: every player's library, not only the controller's
    /// AffectedZone$: Library reads the top card, Exile reads the hidden exiled cards, Battlefield the face-down
    /// permanents. A comma list names each part (Lens of Clarity: the top card and face-down creatures).
    QString zone = QStringLiteral("Library");
    /// IsPresent$ / CheckSVar$ / Condition$ on the host: the server judges it before the look applies.
    StaticCondition condition;
    /// The top-card alternatives of Affected$, read for a Library look.
    ValidSelector librarySelector;
    /// The remaining alternatives, read for a Battlefield look.
    ValidSelector battlefieldSelector;
    /// The selector of an Exile look, read as a whole.
    ValidSelector exileSelector;
    /// Whose hands a shared `AffectedZone$ Hand` reveal shows (Revelation: every hand; Telepathy: the opponents').
    enum class HandScope
    {
        None,
        All,       ///< no Affected$: every player's hand
        Opponents, ///< `Affected$ Card.OppOwn`: the controller's opponents' hands
        Own,       ///< `Affected$ Card.YouOwn`: only the controller's own hand (Enduring Renewal)
    };
    HandScope handScope = HandScope::None;
    QStringList reasons;

    /// Whether AffectedZone$ names @p zoneWord (one Forge zone word, e.g. `Library`); a list names each of its words.
    [[nodiscard]] bool coversZone(const QString &zoneWord) const;
    [[nodiscard]] bool isSupported() const
    {
        return present && reasons.isEmpty();
    }

    static LookTopStatic parse(const ScriptAbility &ability);
};

/**
 * PLOT-ZONE (CR 702.170): `Mode$ PlotZone | ValidCard$ Card.TopLibrary+YouCtrl[+nonLand]` lets its controller plot
 * the top card of their library (Fblthp, Lost on the Range); the plot cost comes from the `AddKeyword$ Plot:CardManaCost`
 * line of the same card (LibraryPlotGrant). Any other card selector is a reason.
 */
struct PlotZoneStatic
{
    bool present = false;
    bool nonLand = false; ///< the selector excludes lands
    QStringList reasons;

    [[nodiscard]] bool isSupported() const
    {
        return present && reasons.isEmpty();
    }
    static PlotZoneStatic parse(const ScriptAbility &ability);
};

/// PLOT-ZONE: `Mode$ Continuous | Affected$ Card.TopLibrary+YouCtrl | AffectedZone$ Library | AddKeyword$ Plot:CardManaCost`
/// gives the top card of the controller's library Plot at its own mana cost. Read by the plot special action.
struct LibraryPlotGrant
{
    bool present = false;
    QStringList reasons;

    [[nodiscard]] bool isSupported() const
    {
        return present && reasons.isEmpty();
    }
    static LibraryPlotGrant parse(const ScriptAbility &ability);
};

} // namespace rules

#endif
