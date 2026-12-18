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
 * `MayPlayLimit$ 1` ("once each turn, play one of them") is read into `limit`; the server tracks the per-turn count
 * itself, keyed by the host card and which static line this is (LIVE-LIMIT), whether the selector remembers specific
 * cards (`IsRemembered`, `ExiledWithSource`) or just names every matching card in the zone (Muldrotha, Karador).
 * Only `MayPlayLimit$ 1` is read; any other value keeps the `mayplay:limit` reason.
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
    };
    bool present = false;
    Who who = Who::You;
    bool withFlash =
        false;    ///< `MayPlayWithFlash$ True`: the spell may be cast at instant speed through this permission
    QString zone; ///< AffectedZone$: Graveyard, Exile or Library
    QString
        effectZone; ///< where the host must be for the static to apply: Battlefield (default), Graveyard, Exile, All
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
    /// `MayPlayDontGrantZonePermissions$ True`: the line only changes a price, it grants no play-from-zone right. It is
    /// read cleanly (no reasons) but lists no permission, so `isSupported()` stays false for the server.
    bool costOnly = false;
    /// FLASHBACK-GRANT: a spell cast with this permission is exiled instead of going to the graveyard
    /// (`ReplaceGraveyard$ Exile`, or a granted Flashback).
    bool exileAfter = false;
    /// FLASHBACK-GRANT: the line gives cards in a graveyard Flashback for their mana cost (`AddKeyword$ Flashback`). A
    /// card without a mana cost can't be cast this way (CR 118.6).
    bool flashback = false;
    QStringList reasons;

    /// True when the server has a permission to list.
    [[nodiscard]] bool isSupported() const
    {
        return present && reasons.isEmpty() && !costOnly;
    }

    static PlayPermissionStatic parse(const ScriptAbility &ability);
};

/// FLASHBACK-GRANT: true for the Pump / PumpAll form that gives cards in a graveyard Flashback for their mana cost
/// until end of turn: `PumpZone$ Graveyard | KW$ Flashback` and no other pump. A `Flashback:<cost>` is a different
/// price, which the server can't charge, so it is not this form.
[[nodiscard]] bool isFlashbackPump(const ScriptAbility &ability);

/// FLASHBACK-GRANT: whether @p manaCost (a face's ManaCost line) is a cost that can be paid: false for `no cost` and
/// for a missing line.
[[nodiscard]] bool hasPayableManaCost(const QString &manaCost);

/**
 * MAYLOOKAT-TOPLIB: a static that shows the top card of a library while its host is on the battlefield:
 * `S:Mode$ Continuous | Affected$ Card.TopLibrary[+YouCtrl|+YouOwn] | AffectedZone$ Library | MayLookAt$ You|Player`.
 *
 * `MayLookAt$ You` lets the host's controller look at the top card of their own library any time (the library's
 * "always look at top card" property). `MayLookAt$ Player` plays with it revealed to everyone ("always reveal top
 * card"). With no owner word the static covers every player's library. Anything else (a typed selector, another
 * zone, a remembered player, a condition, a host outside the battlefield) keeps a specific reason and stays manual.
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
    QStringList reasons;

    [[nodiscard]] bool isSupported() const
    {
        return present && reasons.isEmpty();
    }

    static LookTopStatic parse(const ScriptAbility &ability);
};

} // namespace rules

#endif
